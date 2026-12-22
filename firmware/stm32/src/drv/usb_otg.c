/* usb_otg.c -- see usb_otg.h
 *
 * Register-level driver for the OTG_FS core in device mode (RM0090 chapter
 * 34 "USB on-the-go full-speed", sections 34.17 programming model). No HAL.
 * No DMA: the CPU copies packets to / from the core's 1.25 KB FIFO RAM.
 *
 * The full story, with pictures, is in docs/usb_drive.md (sections 4-6). Page
 * numbers below ("p. 1263") are PDF pages of
 * docs/datasheets/RM0090_STM32F407_reference_manual.pdf (rev 23), so they
 * can be opened offline. RM0090 covers both chips of this project (STM32F429
 * on the PCB, STM32F407 on the Discovery board); OTG_FS is the same in both.
 *
 * A few USB words used below:
 *   endpoint (EP)  a numbered data channel of the device. EP0 = control
 *                  (descriptors, address, configuration), always there.
 *                  EP1 IN (0x81, device -> computer) and EP1 OUT (0x01,
 *                  computer -> device) = bulk endpoints of the drive.
 *   IN / OUT       always seen from the computer: IN = to the computer.
 *   packet         at most 64 bytes on a full-speed bulk / control endpoint.
 *   transfer       one or more packets; it ends with a "short" packet
 *                  (< 64 bytes) or when the programmed size is reached.
 *   NAK / STALL    "not now, ask again" / "error, stop" answers to the
 *                  computer. A STALL on a bulk endpoint stays until the
 *                  computer clears it with CLEAR_FEATURE(ENDPOINT_HALT).
 *   SETUP          the 8-byte request that starts every control transfer.
 *
 * FIFO RAM (320 words of 4 bytes), set up in core_init():
 *     RX (all OUT endpoints + SETUP) 128 words   512 B = 8 packets
 *     EP0 TX                          16 words    64 B = 1 packet
 *     EP1 TX                         128 words   512 B = 8 packets
 *
 * Who does what:
 *   OTG_FS_IRQHandler (priority 6, below audio DMA 1/2 and Bluetooth UART 5)
 *     - bus reset, enumeration speed, suspend / wake-up
 *     - EP0: SETUP packets -> usb_std_setup() -> reply / stall (all < 64 B)
 *     - EP1 OUT: copies received packets into the buffer given by
 *       usbd_out_start(); "transfer complete" -> usbd_out_done()
 *     - EP1 IN: fills the TX FIFO from the buffer given by usbd_in_start()
 *       whenever it is half empty; "transfer complete" -> usbd_in_done()
 *   main loop: usb_poll() -> msc_poll() (SCSI commands and SD card access)
 * So enumeration keeps working while the main loop is busy (e.g. 300 ms of
 * practice analysis), and the slow SD access never runs inside an interrupt.
 *
 * HINT: no reaction at all when plugged in -> check VBUS on PA8 (PCB) /
 *       PA9 (Discovery) with the console `status` ("usb: vbus 1"), then D+ (PA12) must sit
 *       at ~3.3 V once connected (internal 1.5k pull-up). "Unknown device /
 *       descriptor request failed" -> 48 MHz clock (PLLQ) or FIFO setup.
 * HINT: the Discovery board's micro-USB socket CN5 is wired to PA9/PA11/
 *       PA12; its VBUS power switch (PC0) must stay OFF in device mode, which
 *       board_init() does (PC0 high).
 */
#include "usb_otg.h"
#include "usb_std.h"
#include "usb_msc.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include "debug.h"

/* ---- register access (CMSIS has only the base struct for OTG) -----------
 * The OTG_FS block (base 0x5000 0000) is split into areas (RM0090 34.16.1
 * "CSR memory map", p. 1254):
 *   OTG   global registers: mode, reset, interrupt status / mask, FIFO sizes
 *   DEV   device registers: address, connect (SDIS), endpoint interrupt masks
 *   INEP(n) / OUTEP(n)  per-endpoint control (CTL), interrupt (INT) and
 *         transfer size (TSIZ) registers, n = 0..3
 *   FIFO(n)  a 4 KB window per endpoint: every 32-bit WRITE pushes one word
 *         into EP n's TX FIFO, every READ (any n, we use 0) pops one word
 *         from the shared RX FIFO. The address inside the window does not
 *         matter, only the access.
 *   PCGCCTL  power and clock gating (0 = PHY clock running). */
#define OTG         USB_OTG_FS
#define DEV         ((USB_OTG_DeviceTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_DEVICE_BASE))
#define INEP(n)     ((USB_OTG_INEndpointTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_IN_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define OUTEP(n)    ((USB_OTG_OUTEndpointTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_OUT_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define FIFO(n)     (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_FIFO_BASE + (n) * USB_OTG_FIFO_SIZE))
#define PCGCCTL     (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_PCGCCTL_BASE))

/* FIFO RAM split, in 32-bit words (total 320 = 1.25 KB). Rules from RM0090
 * 34.13.1 "FIFO RAM allocation, device mode" (p. 1249):
 *   RX  >= 10 (SETUP) + 1 (global OUT NAK) + 2 x (64/4 + 1) (two packets
 *          back to back) + 1 per OUT endpoint = 47; 128 leaves room for 8.
 *   TX  >= one max-size packet of that endpoint (64 B = 16 words).
 * EP1 gets 8 packets so the interrupt refills it less often. */
#define RX_WORDS    128u
#define EP0_WORDS   16u
#define EP1_WORDS   128u
#define N_EPS       4u                  /* OTG_FS has endpoints 0..3 */
/* All write-1-to-clear flags of DIEPINTx / DOEPINTx. Bit 7 is left out:
 * in DIEPINT it is TXFE, a read-only "FIFO empty" status (p. 1306). */
#define EPINT_ALL   0xFB7Fu
#define EPTYP_BULK  2u                  /* DIEPCTL/DOEPCTL EPTYP: 0 control, 1 iso, 2 bulk, 3 interrupt */
#define IRQ_PRIO    6u                  /* below audio DMA (1/2) and Bluetooth UART (5) */

/* GRXSTSP packet status values (RM0090 OTG_FS_GRXSTSP, device mode, p. 1275):
 *   1 global OUT NAK effective   2 OUT data packet received
 *   3 OUT transfer completed     4 SETUP transaction completed
 *   6 SETUP data packet received
 * Only 2 and 6 carry bytes that must be popped from the FIFO; the others are
 * markers (the matching XFRC / STUP interrupts do the work). */
#define PKT_OUT_DATA    2u
#define PKT_SETUP_DATA  6u

/* Power-up stages, stepped by usb_poll() (picture: docs/images/usb_connect.svg):
 *   PH_OFF        clock off, pins inputs, computer sees nothing
 *   PH_MODE_WAIT  core reset and forced to device mode, waiting >= 25 ms
 *   PH_ON         registers set, D+ pull-up on, interrupt running */
enum { PH_OFF = 0, PH_MODE_WAIT, PH_ON };

static uint8_t  s_phase;                /* peripheral power-up stage */
static uint32_t s_t_mode;               /* when device mode was forced (needs 25 ms) */
static uint8_t  s_enabled = 1;          /* usb_enable(): app allows USB (setting + not held) */
static uint8_t  s_vbus, s_vbus_raw;     /* debounced / last raw VBUS pin level */
static uint32_t s_vbus_t;               /* when the raw level last changed (ms) */

static usb_std_state_t s_std;           /* config + halt flags, shared with usb_std.c */
static volatile uint8_t s_suspended;    /* computer asleep (no bus activity for 3 ms) */
static uint8_t  s_setup[8] __attribute__((aligned(4)));   /* last SETUP packet */
static uint8_t  s_ep0_data_sent;        /* EP0 IN data stage in flight: OUT status follows */

/* Hand-over between the main loop (usb_msc.c) and the interrupt. The main
 * loop writes a buffer address and length with the interrupt masked; the
 * interrupt moves the bytes and sets *_done; the main loop reads and clears
 * *_done. volatile: both sides read them. */
/* EP1 IN: ISR fills the FIFO from here */
static const uint8_t *volatile s_in_ptr;    /* next byte to push */
static volatile uint32_t s_in_left;         /* bytes not yet in the FIFO */
static volatile uint8_t  s_in_done;         /* transfer complete (all packets acked) */
/* EP1 OUT: ISR stores packets here */
static uint8_t *volatile s_out_ptr;         /* destination buffer */
static volatile uint32_t s_out_cap, s_out_got;  /* buffer size / bytes received (may exceed cap) */
static volatile uint8_t  s_out_done, s_out_armed;   /* transfer complete / a buffer is waiting */

/* ------------------------------------------------------------ helpers */
/* Busy-wait until bits clear / set, at most 200000 reads (a few ms at
 * 168 MHz). The core answers in microseconds; a timeout means it is stuck
 * (e.g. its clock is off). Then -1 is returned and the caller carries on:
 * a hung USB core must never hang the player. */
static int wait_clear(__IO uint32_t *reg, uint32_t mask)
{
    for (uint32_t n = 0; n < 200000u; n++) if (!(*reg & mask)) return 0;
    return -1;
}

static int wait_set(__IO uint32_t *reg, uint32_t mask)
{
    for (uint32_t n = 0; n < 200000u; n++) if (*reg & mask) return 0;
    return -1;
}

/* Empty a TX FIFO (data queued for a reply nobody wants any more) or the RX
 * FIFO. RM0090 OTG_FS_GRSTCTL (p. 1265): flush only while the AHB side is
 * idle (AHBIDL), and wait until the core clears the flush bit. */
static void flush_tx(uint32_t fifo)     /* fifo = endpoint number; 0x10 = all TX FIFOs */
{
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_TXFFLSH | (fifo << USB_OTG_GRSTCTL_TXFNUM_Pos);
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_TXFFLSH);
}

static void flush_rx(void)
{
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_RXFFLSH;
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_RXFFLSH);
}

/* Copy n bytes to an endpoint's TX FIFO, 32 bits at a time. The caller has
 * checked there is room. The last word is padded; the core sends only the
 * byte count programmed in DIEPTSIZ. */
static void fifo_write(uint32_t ep, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4u) {
        uint32_t w = 0, k = n - i < 4u ? n - i : 4u;
        for (uint32_t j = 0; j < k; j++) w |= (uint32_t)p[i + j] << (8u * j);
        FIFO(ep) = w;
    }
}

/* Pop n bytes from the RX FIFO; keep at most cap of them in p (p may be 0). */
static void fifo_read(uint8_t *p, uint32_t n, uint32_t cap)
{
    for (uint32_t i = 0; i < n; i += 4u) {
        uint32_t w = FIFO(0);
        for (uint32_t j = 0; j < 4u && i + j < n; j++) {
            if (p && i + j < cap) p[i + j] = (uint8_t)(w >> (8u * j));
        }
    }
}

/* ------------------------------------------------------------ EP0 */
/* A control transfer has 2 or 3 stages (USB 2.0 8.5.3, p. 253 of the USB pdf):
 *   SETUP (8 bytes, computer -> device)
 *   [DATA IN: our reply, e.g. a descriptor]
 *   STATUS: an empty packet in the other direction (OUT after a DATA IN,
 *           IN when there was no data stage)
 * EP0 is always ready for a SETUP: the core accepts one even while the
 * endpoint is NAKing or stalled. */

/* Arm EP0 OUT for SETUP packets (up to 3 back-to-back, RM0090 34.17.5).
 * DOEPTSIZ0 (p. 1310): STUPCNT = 3 SETUPs, PKTCNT = 1, XFRSIZ = 3 x 8 bytes. */
static void ep0_setup_arm(void)
{
    OUTEP(0)->DOEPTSIZ = (3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos) | (1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | (3u * 8u);
}

/* EP0 IN: one packet (every reply is < 64 bytes) or a zero-length status.
 * Program size and packet count (DIEPTSIZ0), enable the endpoint, then push
 * the bytes; the core sends them at the computer's next IN token.
 * If a reply ever grows past 64 bytes, this must send several packets. */
static void ep0_send(const uint8_t *d, uint32_t len)
{
    INEP(0)->DIEPTSIZ = (1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos) | len;
    INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_CNAK | USB_OTG_DIEPCTL_EPENA;
    if (len) fifo_write(0, d, len);
}

/* After an IN data stage the host sends a zero-length OUT status packet. */
static void ep0_status_out_arm(void)
{
    OUTEP(0)->DOEPTSIZ = (3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos) | (1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | USB_EP0_SIZE;
    OUTEP(0)->DOEPCTL |= USB_OTG_DOEPCTL_CNAK | USB_OTG_DOEPCTL_EPENA;
}

/* Unsupported request: STALL both directions of EP0. */
static void ep0_stall(void)
{
    /* cleared by the core when the next SETUP arrives */
    INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_STALL;
    OUTEP(0)->DOEPCTL |= USB_OTG_DOEPCTL_STALL;
}

/* ------------------------------------------------------------ EP1 (bulk) */
/* Forget any transfer in progress (software side only; registers untouched). */
static void ep1_reset_sw(void)
{
    s_in_left = 0;
    s_in_done = 0;
    s_out_done = 0;
    s_out_armed = 0;
    s_out_got = 0;
    s_std.halt_in = 0;
    s_std.halt_out = 0;
}

/* SET_CONFIGURATION 1: activate EP1 IN and OUT as 64-byte bulk endpoints
 * (RM0090 "Endpoint initialization on SetConfiguration", p. 1342).
 * DIEPCTL1 / DOEPCTL1 fields (p. 1299): MPSIZ = 64, EPTYP = bulk,
 * TXFNUM = 1 (IN uses TX FIFO 1 = DIEPTXF1), SD0PID = start with DATA0,
 * USBAEP = endpoint active, SNAK = answer NAK until a transfer is armed.
 * DAINTMSK (p. 1295): bit n = IN endpoint n, bit 16 + n = OUT endpoint n. */
static void ep1_open(void)
{
    INEP(1)->DIEPCTL = USB_BULK_SIZE | (EPTYP_BULK << USB_OTG_DIEPCTL_EPTYP_Pos) | (1u << USB_OTG_DIEPCTL_TXFNUM_Pos) |
                       USB_OTG_DIEPCTL_SD0PID_SEVNFRM | USB_OTG_DIEPCTL_USBAEP | USB_OTG_DIEPCTL_SNAK;
    OUTEP(1)->DOEPCTL = USB_BULK_SIZE | (EPTYP_BULK << USB_OTG_DOEPCTL_EPTYP_Pos) |
                        USB_OTG_DOEPCTL_SD0PID_SEVNFRM | USB_OTG_DOEPCTL_USBAEP | USB_OTG_DOEPCTL_SNAK;
    DEV->DAINTMSK |= (1u << 1) | (1u << 17);
    ep1_reset_sw();
}

/* Disable EP1 OUT the RM0090 way (34.17.6 "disabling an OUT endpoint"):
 * global OUT NAK first, then EPDIS, wait for EPDISD, release the NAK. */
static void ep1_out_disable(void)
{
    if (!(OUTEP(1)->DOEPCTL & USB_OTG_DOEPCTL_EPENA)) return;
    DEV->DCTL |= USB_OTG_DCTL_SGONAK;
    (void)wait_set(&OTG->GINTSTS, USB_OTG_GINTSTS_BOUTNAKEFF);
    OUTEP(1)->DOEPCTL |= USB_OTG_DOEPCTL_SNAK | USB_OTG_DOEPCTL_EPDIS;
    (void)wait_set(&OUTEP(1)->DOEPINT, USB_OTG_DOEPINT_EPDISD);
    OUTEP(1)->DOEPINT = USB_OTG_DOEPINT_EPDISD;
    DEV->DCTL |= USB_OTG_DCTL_CGONAK;
}

/* Disable EP1 IN: NAK, then EPDIS, wait for EPDISD; the caller flushes. */
static void ep1_in_disable(void)
{
    if (!(INEP(1)->DIEPCTL & USB_OTG_DIEPCTL_EPENA)) return;
    INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_SNAK;
    INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_EPDIS;
    (void)wait_set(&INEP(1)->DIEPINT, USB_OTG_DIEPINT_EPDISD);
    INEP(1)->DIEPINT = USB_OTG_DIEPINT_EPDISD;
}

/* SET_CONFIGURATION 0, bus reset or power-down: stop both EP1 directions,
 * mask their interrupts, drop queued IN data. */
static void ep1_close(void)
{
    DEV->DAINTMSK &= ~((1u << 1) | (1u << 17));
    DEV->DIEPEMPMSK &= ~(1u << 1);
    ep1_in_disable();
    INEP(1)->DIEPCTL &= ~USB_OTG_DIEPCTL_USBAEP;
    ep1_out_disable();
    OUTEP(1)->DOEPCTL &= ~USB_OTG_DOEPCTL_USBAEP;
    INEP(1)->DIEPINT = EPINT_ALL;
    OUTEP(1)->DOEPINT = EPINT_ALL;
    flush_tx(1);
    ep1_reset_sw();
}

/* Fill EP1's TX FIFO with as many whole packets as fit (ISR, and once from
 * usbd_in_start with the interrupt masked). DTXFSTS1.INEPTFSAV (p. 1312) is
 * the free space in 32-bit words. When the FIFO is full we return; the TXFE
 * interrupt (FIFO half empty, GAHBCFG.TXFELVL = 0) calls us again. */
static void ep1_fill(void)
{
    while (s_in_left) {
        uint32_t n = s_in_left > USB_BULK_SIZE ? USB_BULK_SIZE : s_in_left;
        if ((INEP(1)->DTXFSTS & USB_OTG_DTXFSTS_INEPTFSAV) < (n + 3u) / 4u) return;   /* full: wait for TXFE */
        fifo_write(1, s_in_ptr, n);
        s_in_ptr += n;
        s_in_left -= n;
    }
    DEV->DIEPEMPMSK &= ~(1u << 1);                  /* everything is in the FIFO */
}

/* Start an IN transfer of len bytes on EP1 (len 0 = one empty packet).
 * PKTCNT = number of packets the core will send; the last one is short
 * unless len is a multiple of 64. The interrupt is masked while we set up,
 * because the ISR also calls ep1_fill() and reads s_in_*. */
void usbd_in_start(const uint8_t *buf, uint32_t len)
{
    uint32_t pk = len ? (len + USB_BULK_SIZE - 1u) / USB_BULK_SIZE : 1u;
    NVIC_DisableIRQ(OTG_FS_IRQn);
    s_in_ptr = buf;
    s_in_left = len;
    s_in_done = 0;
    INEP(1)->DIEPTSIZ = (pk << USB_OTG_DIEPTSIZ_PKTCNT_Pos) | len;
    INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_CNAK | USB_OTG_DIEPCTL_EPENA;
    if (len) {
        DEV->DIEPEMPMSK |= 1u << 1;
        ep1_fill();                                 /* first 512 B now, the rest from TXFE */
    }
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

/* Main loop: 1 once after the IN transfer completed (then cleared). */
int usbd_in_done(void)
{
    if (!s_in_done) return 0;
    s_in_done = 0;
    return 1;
}

/* Receive into buf. If EP1 OUT is still armed (a transfer cut short by a
 * reset recovery), only the destination changes: the next CBW is a short
 * packet (31 bytes) and ends that transfer anyway. */
void usbd_out_start(uint8_t *buf, uint32_t len)
{
    uint32_t pk = (len + USB_BULK_SIZE - 1u) / USB_BULK_SIZE;
    if (!pk) pk = 1;
    NVIC_DisableIRQ(OTG_FS_IRQn);
    s_out_ptr = buf;
    s_out_cap = len;
    s_out_got = 0;
    s_out_done = 0;
    if (!(OUTEP(1)->DOEPCTL & USB_OTG_DOEPCTL_EPENA)) {
        OUTEP(1)->DOEPTSIZ = (pk << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | (pk * USB_BULK_SIZE);
        OUTEP(1)->DOEPCTL |= USB_OTG_DOEPCTL_CNAK | USB_OTG_DOEPCTL_EPENA;
    }
    s_out_armed = 1;
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

/* Main loop: 1 once after the OUT transfer completed; *got = bytes the
 * computer sent (can be more than the buffer: usb_msc.c checks it). */
int usbd_out_done(uint32_t *got)
{
    if (!s_out_done) return 0;
    s_out_done = 0;
    *got = s_out_got;
    return 1;
}

/* Main loop and ISR (SET_FEATURE) both stall; the ISR clears (CLEAR_FEATURE):
 * mask the interrupt so register and flag change together. */
void usbd_stall(uint8_t ep)
{
    NVIC_DisableIRQ(OTG_FS_IRQn);
    if (ep & 0x80u) { INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_STALL; s_std.halt_in = 1; }
    else            { OUTEP(1)->DOEPCTL |= USB_OTG_DOEPCTL_STALL; s_std.halt_out = 1; }
    if (s_phase == PH_ON) NVIC_EnableIRQ(OTG_FS_IRQn);
}

int usbd_halted(uint8_t ep)
{
    /* the ISR clears these: read through a volatile view */
    const volatile usb_std_state_t *st = &s_std;
    return ep & 0x80u ? st->halt_in : st->halt_out;
}

/* CLEAR_FEATURE(ENDPOINT_HALT) from the computer, already allowed by
 * msc_on_clear_halt(). */
static void ep1_clear_stall(uint8_t ep)
{
    /* clearing a halt also resets the data toggle to DATA0 (USB 2.0 9.4.5) */
    if (ep & 0x80u) {
        INEP(1)->DIEPCTL = (INEP(1)->DIEPCTL & ~USB_OTG_DIEPCTL_STALL) | USB_OTG_DIEPCTL_SD0PID_SEVNFRM;
        s_std.halt_in = 0;
    } else {
        OUTEP(1)->DOEPCTL = (OUTEP(1)->DOEPCTL & ~USB_OTG_DOEPCTL_STALL) | USB_OTG_DOEPCTL_SD0PID_SEVNFRM;
        s_std.halt_out = 0;
    }
}

/* Mass storage reset: drop the IN data in flight. EP1 OUT may stay armed
 * (see usbd_out_start). */
void usbd_abort(void)
{
    NVIC_DisableIRQ(OTG_FS_IRQn);
    DEV->DIEPEMPMSK &= ~(1u << 1);
    ep1_in_disable();
    INEP(1)->DIEPINT = USB_OTG_DIEPINT_XFRC;        /* no late "done" for the dropped data */
    flush_tx(1);
    s_in_left = 0;
    s_in_done = 0;
    s_out_done = 0;
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

/* ------------------------------------------------------------ interrupt */
/* A SETUP packet arrived on EP0 (DOEPINT0.STUP). usb_std_setup() (portable,
 * unit-tested) decides the answer; here it is carried out on the registers:
 *   1. register side effects (address, open / close EP1, clear / set halt)
 *   2. then the reply: STALL, DATA IN (+ OUT status later), or IN status. */
static void handle_setup(void)
{
    usb_ctrl_t c;
    /* A new SETUP while an old EP0 reply is still queued (the host gave up
     * on it): drop it, or the next reply would overflow the 64-byte FIFO. */
    if (INEP(0)->DIEPCTL & USB_OTG_DIEPCTL_EPENA) {
        INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_SNAK;
        INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_EPDIS;
        (void)wait_set(&INEP(0)->DIEPINT, USB_OTG_DIEPINT_EPDISD);
        INEP(0)->DIEPINT = USB_OTG_DIEPINT_EPDISD;
        flush_tx(0);
    }
    s_ep0_data_sent = 0;
    usb_std_setup(s_setup, &s_std, &c);

    switch (c.action) {
    case USBA_SET_ADDRESS:                          /* OTG core: before the status stage */
        DEV->DCFG = (DEV->DCFG & ~USB_OTG_DCFG_DAD) | ((uint32_t)c.arg << USB_OTG_DCFG_DAD_Pos);
        break;
    case USBA_SET_CONFIG:
        if (c.arg) ep1_open(); else ep1_close();
        s_std.config = c.arg;
        msc_reset();
        break;
    case USBA_CLEAR_HALT:
        if (msc_on_clear_halt(c.arg)) ep1_clear_stall(c.arg);   /* else: stay stalled (BOT 6.6.1) */
        break;
    case USBA_SET_HALT:
        usbd_stall(c.arg);
        break;
    case USBA_MSC_RESET:
        msc_reset();
        break;
    default:
        break;
    }

    if (c.kind == USBC_STALL) { ep0_stall(); ep0_setup_arm(); return; }
    ep0_send(c.data, c.kind == USBC_DATA_IN ? c.len : 0u);
    s_ep0_data_sent = c.kind == USBC_DATA_IN;
    if (!s_ep0_data_sent) ep0_setup_arm();
}

/* RXFLVL: the RX FIFO holds at least one entry. Pop the status word
 * (GRXSTSP, p. 1275): endpoint, byte count, packet type; then pop exactly
 * that many bytes, or the FIFO gets out of step. SETUP bytes go to
 * s_setup, EP1 OUT bytes to the buffer of usbd_out_start(). (RM0090 34.17.6
 * "Packet read from FIFO", p. 1343.) */
static void rx_fifo_level(void)
{
    uint32_t st = OTG->GRXSTSP;                     /* pop the status entry */
    uint32_t ep = st & USB_OTG_GRXSTSP_EPNUM;
    uint32_t n = (st & USB_OTG_GRXSTSP_BCNT) >> USB_OTG_GRXSTSP_BCNT_Pos;
    uint32_t pkt = (st & USB_OTG_GRXSTSP_PKTSTS) >> USB_OTG_GRXSTSP_PKTSTS_Pos;

    if (pkt == PKT_SETUP_DATA) {
        fifo_read(s_setup, n, sizeof s_setup);
    } else if (pkt == PKT_OUT_DATA && n) {
        if (ep == 1u && s_out_armed) {
            uint32_t got = s_out_got;
            fifo_read(s_out_ptr + got, n, got < s_out_cap ? s_out_cap - got : 0u);
            s_out_got = got + n;                    /* counts extra bytes too: msc checks the size */
        } else {
            fifo_read(0, n, 0);                     /* EP0 OUT data: none is ever expected */
        }
    }
    /* other entries (OUT transfer complete, SETUP complete, global NAK) carry no data */
}

/* OEPINT: an OUT endpoint has an event. DAINT bits 16 + n say which
 * endpoint; its DOEPINT says what: XFRC = transfer complete, STUP = SETUP
 * stage done (the 8 bytes are already in s_setup). */
static void out_ep_irq(void)
{
    uint32_t eps = (DEV->DAINT & DEV->DAINTMSK) >> 16;
    if (eps & 1u) {
        uint32_t f = OUTEP(0)->DOEPINT & DEV->DOEPMSK;
        OUTEP(0)->DOEPINT = f;
        if (f & USB_OTG_DOEPINT_XFRC) ep0_setup_arm();      /* OUT status stage done */
        if (f & USB_OTG_DOEPINT_STUP) handle_setup();
    }
    if (eps & 2u) {
        uint32_t f = OUTEP(1)->DOEPINT & DEV->DOEPMSK;
        OUTEP(1)->DOEPINT = f;
        if ((f & USB_OTG_DOEPINT_XFRC) && s_out_armed) {
            s_out_armed = 0;
            s_out_done = 1;
        }
    }
}

/* IEPINT: an IN endpoint has an event. DAINT bit n = endpoint n.
 *   EP0 XFRC: our reply was sent -> arm the OUT status stage
 *   EP1 XFRC: whole IN transfer sent and acknowledged -> usbd_in_done()
 *   EP1 TXFE: FIFO half empty -> push the next packets (only while
 *             DIEPEMPMSK bit 1 is set, i.e. data is still waiting) */
static void in_ep_irq(void)
{
    uint32_t eps = DEV->DAINT & DEV->DAINTMSK & 0xFFFFu;
    if (eps & 1u) {
        uint32_t f = INEP(0)->DIEPINT & DEV->DIEPMSK;
        INEP(0)->DIEPINT = f;
        if ((f & USB_OTG_DIEPINT_XFRC) && s_ep0_data_sent) {
            s_ep0_data_sent = 0;
            ep0_status_out_arm();
        }
    }
    if (eps & 2u) {
        uint32_t msk = DEV->DIEPMSK | ((DEV->DIEPEMPMSK & 2u) ? USB_OTG_DIEPINT_TXFE : 0u);
        uint32_t f = INEP(1)->DIEPINT & msk;
        if (f & USB_OTG_DIEPINT_XFRC) {
            INEP(1)->DIEPINT = USB_OTG_DIEPINT_XFRC;
            DEV->DIEPEMPMSK &= ~(1u << 1);
            s_in_left = 0;
            s_in_done = 1;
        }
        if (f & USB_OTG_DIEPINT_TXFE) ep1_fill();     /* TXFE is a status bit, not cleared by writing */
    }
}

/* USBRST: the computer reset the bus (after attach, and on errors). Back to
 * address 0, unconfigured, only EP0 ready for SETUP. RM0090 34.17.5
 * "Endpoint initialization on USB reset" (p. 1341): NAK all OUT endpoints,
 * unmask EP0 interrupts, arm EP0 for 3 SETUPs. Also resets the BOT state. */
static void bus_reset(void)
{
    DEV->DCTL &= ~USB_OTG_DCTL_RWUSIG;
    flush_tx(0x10u);
    for (uint32_t i = 0; i < N_EPS; i++) {
        INEP(i)->DIEPINT = EPINT_ALL;
        INEP(i)->DIEPCTL &= ~USB_OTG_DIEPCTL_STALL;
        OUTEP(i)->DOEPINT = EPINT_ALL;
        OUTEP(i)->DOEPCTL &= ~USB_OTG_DOEPCTL_STALL;
        OUTEP(i)->DOEPCTL |= USB_OTG_DOEPCTL_SNAK;
    }
    ep1_close();
    DEV->DAINTMSK = (1u << 0) | (1u << 16);         /* EP0 IN + OUT */
    DEV->DOEPMSK = USB_OTG_DOEPMSK_STUPM | USB_OTG_DOEPMSK_XFRCM;
    DEV->DIEPMSK = USB_OTG_DIEPMSK_XFRCM;
    DEV->DIEPEMPMSK = 0;
    DEV->DCFG &= ~USB_OTG_DCFG_DAD;                 /* address 0 */
    ep0_setup_arm();
    s_std.config = 0;
    s_ep0_data_sent = 0;
    s_suspended = 0;
    msc_reset();
}

/* The one OTG_FS interrupt (vector OTG_FS_IRQn, priority 6). GINTSTS holds
 * the global flags (p. 1267); only unmasked ones are handled. The RX FIFO is
 * drained first so a SETUP is read before its STUP event is processed. Each
 * call is short (at most 16 FIFO entries, a few 64-byte copies), so it never
 * delays audio. */
void OTG_FS_IRQHandler(void)
{
    uint32_t st = OTG->GINTSTS & OTG->GINTMSK;

    if (st & USB_OTG_GINTSTS_RXFLVL) {
        OTG->GINTMSK &= ~USB_OTG_GINTMSK_RXFLVLM;  /* RM0090: mask while popping */
        for (int i = 0; i < 16 && (OTG->GINTSTS & USB_OTG_GINTSTS_RXFLVL); i++) rx_fifo_level();
        OTG->GINTMSK |= USB_OTG_GINTMSK_RXFLVLM;
    }
    if (st & USB_OTG_GINTSTS_OEPINT) out_ep_irq();
    if (st & USB_OTG_GINTSTS_IEPINT) in_ep_irq();
    if (st & USB_OTG_GINTSTS_USBRST) {
        OTG->GINTSTS = USB_OTG_GINTSTS_USBRST;
        bus_reset();
    }
    if (st & USB_OTG_GINTSTS_ENUMDNE) {
        OTG->GINTSTS = USB_OTG_GINTSTS_ENUMDNE;
        INEP(0)->DIEPCTL &= ~USB_OTG_DIEPCTL_MPSIZ; /* MPSIZ 0 = 64-byte EP0 */
        DEV->DCTL |= USB_OTG_DCTL_CGINAK;
    }
    if (st & USB_OTG_GINTSTS_USBSUSP) {
        OTG->GINTSTS = USB_OTG_GINTSTS_USBSUSP;
        s_suspended = 1;
    }
    if (st & USB_OTG_GINTSTS_WKUINT) {
        OTG->GINTSTS = USB_OTG_GINTSTS_WKUINT;
        s_suspended = 0;
    }
}

/* ------------------------------------------------------------ power up/down */
/* Stage 1: clock, pins, core reset, force device mode. The core needs 25 ms
 * after FDMOD before it may be programmed (RM0090 OTG_FS_GUSBCFG, p. 1263),
 * so the rest runs from usb_poll() later instead of blocking the audio loop.
 * Order follows RM0090 34.17.1 "Core initialization" (p. 1323).
 * TRDT = 6: USB turnaround time for an AHB clock >= 32 MHz (table 204, p. 1264;
 * ours is 168 MHz). */
static void core_start(void)
{
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
    RCC->AHB2RSTR |= RCC_AHB2RSTR_OTGFSRST;         /* whole peripheral back to reset state */
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_OTGFSRST;
    gpio_af(PIN_USB_DM, 10u, GPIO_SPEED_HIGH);
    gpio_af(PIN_USB_DP, 10u, GPIO_SPEED_HIGH);

    OTG->GAHBCFG &= ~USB_OTG_GAHBCFG_GINT;
    OTG->GUSBCFG |= USB_OTG_GUSBCFG_PHYSEL;         /* embedded full-speed PHY */
    if (wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL) == 0) {
        OTG->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;      /* core soft reset */
        (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_CSRST);
    }
    DEV->DCTL |= USB_OTG_DCTL_SDIS;                 /* pull-up stays off until core_init() is done */
    /* transceiver on; VBUS sensing off (we read VBUS on a GPIO, PA9 stays free) */
    OTG->GCCFG = USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS;
    /* device mode; turnaround time 6 for an AHB clock >= 32 MHz (ST reference value) */
    OTG->GUSBCFG = (OTG->GUSBCFG & ~(USB_OTG_GUSBCFG_FHMOD | USB_OTG_GUSBCFG_TRDT)) |
                   USB_OTG_GUSBCFG_FDMOD | (6u << USB_OTG_GUSBCFG_TRDT_Pos);
    s_t_mode = millis();
    s_phase = PH_MODE_WAIT;
}

/* Stage 2: device registers, FIFOs, interrupts, then the D+ pull-up.
 * RM0090 34.17.3 "Device initialization" (p. 1324): DCFG speed, interrupt
 * masks; FIFO sizes per 34.13.1 (p. 1249). Clearing DCTL.SDIS (p. 1291) is
 * last: it switches on the internal 1.5 k pull-up on D+, which is how a
 * full-speed device tells the computer "I am here" (USB 2.0 7.1.7.3). */
static void core_init(void)
{
    PCGCCTL = 0;                                    /* PHY clock running */
    DEV->DCTL |= USB_OTG_DCTL_SDIS;                 /* stay invisible while we set up */
    DEV->DCFG = (DEV->DCFG & ~(USB_OTG_DCFG_DSPD | USB_OTG_DCFG_DAD | USB_OTG_DCFG_PFIVL)) | USB_OTG_DCFG_DSPD;   /* 3 = full speed */

    OTG->GRXFSIZ = RX_WORDS;
    OTG->DIEPTXF0_HNPTXFSIZ = (EP0_WORDS << 16) | RX_WORDS;
    OTG->DIEPTXF[0] = (EP1_WORDS << 16) | (RX_WORDS + EP0_WORDS);   /* DIEPTXF1 = EP1's FIFO */
    flush_tx(0x10u);
    flush_rx();

    DEV->DIEPMSK = 0;
    DEV->DOEPMSK = 0;
    DEV->DAINTMSK = 0;
    DEV->DIEPEMPMSK = 0;
    for (uint32_t i = 0; i < N_EPS; i++) {
        INEP(i)->DIEPCTL = (INEP(i)->DIEPCTL & USB_OTG_DIEPCTL_EPENA) ? USB_OTG_DIEPCTL_EPDIS | USB_OTG_DIEPCTL_SNAK : 0u;
        INEP(i)->DIEPTSIZ = 0;
        INEP(i)->DIEPINT = EPINT_ALL;
        OUTEP(i)->DOEPCTL = (OUTEP(i)->DOEPCTL & USB_OTG_DOEPCTL_EPENA) ? USB_OTG_DOEPCTL_EPDIS | USB_OTG_DOEPCTL_SNAK : 0u;
        OUTEP(i)->DOEPTSIZ = 0;
        OUTEP(i)->DOEPINT = EPINT_ALL;
    }

    s_std.config = 0;
    ep1_reset_sw();
    s_ep0_data_sent = 0;
    s_suspended = 0;

    OTG->GINTSTS = 0xBFFFFFFFu;                     /* clear everything pending */
    OTG->GINTMSK = USB_OTG_GINTMSK_USBRST | USB_OTG_GINTMSK_ENUMDNEM | USB_OTG_GINTMSK_RXFLVLM |
                   USB_OTG_GINTMSK_IEPINT | USB_OTG_GINTMSK_OEPINT | USB_OTG_GINTMSK_USBSUSPM | USB_OTG_GINTMSK_WUIM;
    OTG->GAHBCFG |= USB_OTG_GAHBCFG_GINT;           /* TXFELVL = 0: TXFE when half empty */
    NVIC_SetPriority(OTG_FS_IRQn, IRQ_PRIO);
    NVIC_EnableIRQ(OTG_FS_IRQn);

    DEV->DCTL &= ~USB_OTG_DCTL_SDIS;                /* D+ pull-up on: the computer sees us */
    s_phase = PH_ON;
    LOGI("usb", "connected (pull-up on)");
}

static void core_stop(void)
{
    if (s_phase == PH_OFF) return;
    NVIC_DisableIRQ(OTG_FS_IRQn);
    DEV->DCTL |= USB_OTG_DCTL_SDIS;                 /* pull-up off: the drive vanishes */
    OTG->GAHBCFG &= ~USB_OTG_GAHBCFG_GINT;
    OTG->GCCFG = 0;                                 /* transceiver off */
    RCC->AHB2ENR &= ~RCC_AHB2ENR_OTGFSEN;
    gpio_in(PIN_USB_DM, 0);
    gpio_in(PIN_USB_DP, 0);
    s_std.config = 0;
    ep1_reset_sw();
    s_suspended = 0;
    s_phase = PH_OFF;
    msc_reset();
    LOGI("usb", "disconnected");
}

/* ------------------------------------------------------------ public */
/* Once at start-up: serial number from the chip's 96-bit unique ID (at
 * 0x1FFF7A10; BOT 4.1.1 wants at least 12 hex digits, we give 24), pins as
 * inputs. The core itself stays off until a cable appears (usb_poll). */
void usb_init(void)
{
    char sn[25];
    static const char hex[] = "0123456789ABCDEF";
    const uint32_t *uid = (const uint32_t *)UID_BASE;   /* 96-bit unique ID: our serial number */
    for (int w = 0; w < 3; w++)
        for (int i = 0; i < 8; i++) sn[w * 8 + i] = hex[(uid[w] >> (28 - 4 * i)) & 0xFu];
    sn[24] = 0;
    usb_std_init(sn);

    gpio_in(PIN_USB_VBUS, USB_VBUS_PULL);           /* board.h: pull-down on DISC1, none on the PCB divider */
    gpio_in(PIN_USB_DM, 0);
    gpio_in(PIN_USB_DP, 0);
}

void usb_enable(int on) { s_enabled = (uint8_t)(on != 0); }

/* Before STOP mode / power off: everything off now, and stay off. */
void usb_shutdown(void)
{
    s_enabled = 0;
    core_stop();
}

int usb_vbus(void)       { return s_vbus; }
int usb_connected(void)  { return s_phase == PH_ON; }
int usb_configured(void) { return s_phase == PH_ON && s_std.config; }
int usb_suspended(void)  { return s_suspended; }

/* Main loop, every pass. Debounce VBUS, step the power-up stages, and once
 * the computer has configured us, run the mass-storage state machine (a few
 * steps per pass so the player keeps its timing; each SD access ~1-2 ms). */
void usb_poll(void)
{
    /* VBUS debounce: 50 ms stable (a cable bounces while it slides in) */
    uint32_t now = millis();
    uint8_t raw = (uint8_t)gpio_read(PIN_USB_VBUS);
    if (raw != s_vbus_raw) { s_vbus_raw = raw; s_vbus_t = now; }
    else if (raw != s_vbus && now - s_vbus_t >= 50u) s_vbus = raw;

    int want = s_vbus && s_enabled;
    if (!want) { core_stop(); return; }
    if (s_phase == PH_OFF) core_start();
    if (s_phase == PH_MODE_WAIT) {
        if (now - s_t_mode < 30u) return;
        core_init();
    }
    if (!s_std.config) return;
    /* mass storage: a few steps per call (each SD access is ~1-2 ms) */
    for (int i = 0; i < 8 && msc_poll(); i++) { }
}
