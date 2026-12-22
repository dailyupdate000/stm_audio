/* usb_host.c -- see usb_host.h
 *
 * OTG_FS as a USB host for one keyboard / mouse, polled from the main loop.
 *
 * Power-up (RM0090 34.17.1 core init p. 1323, 34.17.2 host init p. 1324):
 *   usbh_start()  clock + core reset, FHMOD (forced host mode), then the
 *                 core needs 25 ms before it may be programmed (GUSBCFG
 *                 FHMOD, p. 1263) -> PH_MODE_WAIT, finished in usbh_port_poll():
 *   host_init()   48 MHz PHY clock (HCFG.FSLSPCS = 01), frame interval,
 *                 FIFO sizes, port power bit (HPRT.PPWR)
 *
 * Port (usbh_port_poll, USB 2.0 7.1.7.3 and 7.1.7.5):
 *
 *   P_WAIT --PCSTS=1--> P_DEBOUNCE --100 ms--> P_RESET --60 ms--> P_ENABLE
 *      ^                    |  (unplugged)       (PRST=1)  (PRST=0)   |
 *      +--------------------+                                         |
 *      |          speed / clock mismatch: change FSLSPCS, reset again |
 *      |                                                              v
 *      +---------------- unplugged (PCSTS=0) ------- P_READY <--20 ms-- P_RECOVER
 *
 * A low-speed device needs the 6 MHz PHY clock (HCFG.FSLSPCS = 10, HFIR =
 * 6000 clocks per 1 ms frame); after changing FSLSPCS the port must be reset
 * again (RM0090 34.17.2 step 11, p. 1324). Full speed: 48 MHz, HFIR 48000.
 *
 * Transfers (RM0090 34.17.4 "Host programming model", pp. 1325-1341):
 *   - program HCTSIZ (bytes, packets, first data PID) and HCCHAR (device
 *     address, endpoint, direction, type, max packet), set CHENA
 *   - OUT: write the packet into the channel's FIFO (word writes)
 *   - IN:  packets arrive in the shared RX FIFO; GRXSTSP tells which channel
 *     and how many bytes (PKTSTS 0010 = data). After each full packet the
 *     channel is enabled again for the next one (fig. 399, p. 1331)
 *   - the result shows in HCINT: XFRC done, NAK busy, STALL refused,
 *     TXERR/BBERR/DTERR/FRMOR transmission problems
 *   - then the channel is halted (CHDIS + CHENA) and we wait for CHH
 *     before using it again (p. 1325 "Halting a channel")
 * A NAK on a control transfer means "not ready yet": the channel is halted
 * and enabled again (retry) until the step's time limit. A NAK on an
 * interrupt IN means "no new report" and ends that poll (UH_NAK).
 *
 * Interrupt IN timing: the channel must be enabled with HCCHAR.ODDFRM set
 * to the parity of the NEXT frame (p. 1336 step a); HFNUM gives the
 * current frame number.
 *
 * HINT: if a device never enumerates, the console command "usb" shows the
 *       port state, speed and error count. A port that keeps going back to
 *       P_WAIT means VBUS collapses (current limit, bad cable) or D+/D- are
 *       swapped; "usb errors" growing with TXERR means a bad connection.
 * HINT: RM0090 34.17.4 pseudo-code (pp. 1328-1336) is the reference for
 *       every case handled in ch_poll().
 */
#include "usb_host.h"
#include "usb_hid.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include "debug.h"

/* ------------------------------------------------------------ registers */
#define OTG     USB_OTG_FS
#define HOST    ((USB_OTG_HostTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_BASE))
#define HPRT    (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_PORT_BASE))
#define HC(n)   ((USB_OTG_HostChannelTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_CHANNEL_BASE + (n) * USB_OTG_HOST_CHANNEL_SIZE))
#define FIFO(n) (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_FIFO_BASE + (n) * USB_OTG_FIFO_SIZE))
#define PCGCCTL (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_PCGCCTL_BASE))

/* HPRT bits that are cleared by writing 1 (rc_w1, p. 1283-1285). PENA is
 * one of them: writing 1 back DISABLES the port. Every read-modify-write of
 * HPRT must mask them out. */
#define HPRT_W1C    (USB_OTG_HPRT_PENA | USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG)
static uint32_t hprt_rw(void) { return HPRT & ~HPRT_W1C; }

/* FIFO sizes in 32-bit words; the OTG_FS has 1.25 KB = 320 words (34.12).
 * RX: 1 packet of 64 bytes + status words with room to spare.
 * Non-periodic TX (SETUP, status OUT) and periodic TX (unused, no
 * interrupt OUT) get 64 words each. */
#define RX_WORDS    128u
#define NPTX_WORDS  64u
#define PTX_WORDS   64u

#define CH_CTRL_OUT 0u
#define CH_CTRL_IN  1u
#define CH_INTR(p)  (2u + (p))
#define N_CH        4u

#define EPTYP_CTRL  0u              /* HCCHAR.EPTYP */
#define EPTYP_INTR  3u
#define PID_DATA0   0u              /* HCTSIZ.DPID (p. 1289) */
#define PID_DATA1   2u
#define PID_SETUP   3u
#define PKT_IN_DATA 2u              /* GRXSTSP.PKTSTS (p. 1274) */

#define STEP_LIMIT_MS 600u          /* one control stage: device may NAK up to 500 ms (USB 2.0 9.2.6.4) */
#define HALT_LIMIT_MS 20u           /* CHH should come within a frame or two */
#define HCINT_ERRS  (USB_OTG_HCINT_TXERR | USB_OTG_HCINT_BBERR | USB_OTG_HCINT_DTERR | USB_OTG_HCINT_FRMOR | USB_OTG_HCINT_AHBERR)

/* ------------------------------------------------------------ state */
enum { PH_OFF, PH_MODE_WAIT, PH_ON };
enum { P_WAIT, P_DEBOUNCE, P_RESET, P_ENABLE, P_RECOVER, P_READY, P_GIVEUP };
enum { CS_IDLE, CS_RUN, CS_HALT };              /* channel state */
enum { R_RETRY = 9 };                           /* internal result: enable again */

typedef struct {
    uint8_t  state, type, is_in, dev, ep, mps, pid;
    int8_t   res;                               /* result to report after the halt */
    uint8_t *buf;
    uint16_t cap, got, len;
    uint8_t  errs;
    uint32_t t0, t_halt;
    const uint8_t *out;                         /* OUT data (re-sent on retry) */
} chan_t;

static uint8_t  s_phase, s_port, s_resets, s_low;
static uint32_t s_t_phase, s_t_port;
static uint32_t s_errors;
static chan_t   s_ch[N_CH];

/* control transfer: SETUP -> optional DATA IN -> STATUS */
enum { C_IDLE, C_SETUP, C_DATA, C_STATUS };
static struct {
    uint8_t  stage, dev, mps0;
    uint8_t  setup[8] __attribute__((aligned(4)));
    uint8_t *data;
    uint16_t len, got;
} s_ctl;

/* interrupt pipes */
static struct { uint8_t dev, ep, mps, pid, open; } s_pipe[2];

/* ------------------------------------------------------------ helpers */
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
/* RM0090 OTG_FS_GRSTCTL (p. 1265): flush while AHB idle, wait for the bit to clear */
static void flush_fifos(void)
{
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_TXFFLSH | (0x10u << USB_OTG_GRSTCTL_TXFNUM_Pos);   /* all TX FIFOs */
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_TXFFLSH);
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_RXFFLSH;
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_RXFFLSH);
}

/* ------------------------------------------------------------ channels */
/* Halt channel n: CHDIS + CHENA queues a "disable" request; the core
 * answers with HCINT.CHH (p. 1325). If the request queue is full, CHDIS
 * alone flushes the queued requests instead. */
static void ch_halt(uint8_t n)
{
    chan_t *c = &s_ch[n];
    uint32_t room = c->type == EPTYP_INTR ? (HOST->HPTXSTS & USB_OTG_HPTXSTS_PTXQSAV)
                                          : (OTG->HNPTXSTS & USB_OTG_GNPTXSTS_NPTQXSAV);
    uint32_t v = HC(n)->HCCHAR | USB_OTG_HCCHAR_CHDIS;
    if (room) v |= USB_OTG_HCCHAR_CHENA; else v &= ~USB_OTG_HCCHAR_CHENA;
    HC(n)->HCCHAR = v;
    c->state = CS_HALT;
    c->t_halt = millis();
}

/* Program and enable channel n for one transfer (RM0090 34.17.4
 * "Channel initialization" steps 4-6, p. 1325). */
static void ch_go(uint8_t n)
{
    chan_t *c = &s_ch[n];
    uint32_t pkts = c->len ? (c->len + c->mps - 1u) / c->mps : 1u;
    uint32_t bytes = c->is_in ? pkts * c->mps : c->len;     /* IN: whole packets (p. 1289) */
    HC(n)->HCINT = 0x7FFu;                                  /* clear old flags */
    HC(n)->HCINTMSK = USB_OTG_HCINTMSK_XFRCM | USB_OTG_HCINTMSK_CHHM | USB_OTG_HCINTMSK_STALLM |
                      USB_OTG_HCINTMSK_NAKM | USB_OTG_HCINTMSK_TXERRM | USB_OTG_HCINTMSK_BBERRM |
                      USB_OTG_HCINTMSK_FRMORM | USB_OTG_HCINTMSK_DTERRM | USB_OTG_HCINTMSK_AHBERR;
    HC(n)->HCTSIZ = (bytes << USB_OTG_HCTSIZ_XFRSIZ_Pos) | (pkts << USB_OTG_HCTSIZ_PKTCNT_Pos) |
                    ((uint32_t)c->pid << USB_OTG_HCTSIZ_DPID_Pos);
    uint32_t ch = ((uint32_t)c->mps << USB_OTG_HCCHAR_MPSIZ_Pos) | ((uint32_t)c->ep << USB_OTG_HCCHAR_EPNUM_Pos) |
                  ((uint32_t)c->type << USB_OTG_HCCHAR_EPTYP_Pos) | (1u << USB_OTG_HCCHAR_MC_Pos) |
                  ((uint32_t)c->dev << USB_OTG_HCCHAR_DAD_Pos);
    if (c->is_in) ch |= USB_OTG_HCCHAR_EPDIR;
    /* LSDEV stays 0: it is only for a low-speed device behind a full-speed
     * hub; a low-speed device on our own port runs with the 6 MHz clock. */
    if (c->type == EPTYP_INTR && !(HOST->HFNUM & 1u)) ch |= USB_OTG_HCCHAR_ODDFRM;  /* next frame is odd */
    HC(n)->HCCHAR = ch | USB_OTG_HCCHAR_CHENA;
    if (!c->is_in && c->len) {                              /* OUT data: whole words into the channel FIFO */
        uint32_t w = 0;
        for (uint16_t i = 0; i < c->len; i++) {
            w |= (uint32_t)c->out[i] << (8u * (i & 3u));
            if ((i & 3u) == 3u || i + 1u == c->len) { FIFO(n) = w; w = 0; }
        }
    }
    c->state = CS_RUN;
}

static void ch_start(uint8_t n, uint8_t dev, uint8_t ep, uint8_t type, uint8_t is_in, uint8_t mps,
                     uint8_t pid, uint8_t *buf, const uint8_t *out, uint16_t len)
{
    chan_t *c = &s_ch[n];
    c->dev = dev; c->ep = ep; c->type = type; c->is_in = is_in;
    c->mps = mps ? mps : 8u; c->pid = pid;
    c->buf = buf; c->cap = is_in ? len : 0u; c->got = 0; c->len = len;
    c->out = out; c->errs = 0; c->res = UH_ERR;
    c->t0 = millis();
    ch_go(n);
}

/* Pop everything waiting in the shared RX FIFO (fig. 397, p. 1327). Only
 * PKTSTS 0010 (IN data) carries bytes; "transfer completed" and "channel
 * halted" entries are just popped, which lets the core raise XFRC / CHH. */
static void rx_drain(void)
{
    for (int k = 0; k < 8 && (OTG->GINTSTS & USB_OTG_GINTSTS_RXFLVL); k++) {
        uint32_t st = OTG->GRXSTSP;
        uint32_t n = st & USB_OTG_GRXSTSP_EPNUM;             /* CHNUM in host mode */
        uint32_t bytes = (st & USB_OTG_GRXSTSP_BCNT) >> USB_OTG_GRXSTSP_BCNT_Pos;
        uint32_t sts = (st & USB_OTG_GRXSTSP_PKTSTS) >> USB_OTG_GRXSTSP_PKTSTS_Pos;
        if (sts != PKT_IN_DATA || !bytes) continue;
        chan_t *c = n < N_CH ? &s_ch[n] : 0;
        for (uint32_t i = 0; i < bytes; i += 4u) {
            uint32_t w = FIFO(0);                           /* any FIFO address pops the RX FIFO */
            for (uint32_t b = 0; b < 4u && i + b < bytes; b++)
                if (c && c->got + i + b < c->cap) c->buf[c->got + i + b] = (uint8_t)(w >> (8u * b));
        }
        if (!c) continue;
        c->got = (uint16_t)(c->got + bytes);
        /* full packet and more expected: ask for the next one (fig. 399 step e) */
        if (bytes == c->mps && (HC(n)->HCTSIZ & USB_OTG_HCTSIZ_PKTCNT))
            HC(n)->HCCHAR = (HC(n)->HCCHAR & ~USB_OTG_HCCHAR_CHDIS) | USB_OTG_HCCHAR_CHENA;
    }
}

/* Advance channel n; returns UH_BUSY or the final UH_xxx (once). */
static int ch_poll(uint8_t n)
{
    chan_t *c = &s_ch[n];
    if (c->state == CS_IDLE) return UH_ERR;
    rx_drain();
    uint32_t f = HC(n)->HCINT;
    uint32_t now = millis();

    if (c->state == CS_RUN) {
        if (f & USB_OTG_HCINT_XFRC) {
            HC(n)->HCINT = USB_OTG_HCINT_XFRC | USB_OTG_HCINT_ACK | USB_OTG_HCINT_NAK;
            c->res = UH_OK;
            if (c->type == EPTYP_INTR) { c->state = CS_IDLE; return UH_OK; }   /* PKTCNT 0: free (p. 1334) */
            ch_halt(n);                                     /* bulk/control: disable after XFRC (p. 1332 i) */
        } else if (f & USB_OTG_HCINT_STALL) {
            c->res = UH_STALL;
            ch_halt(n);
        } else if (f & USB_OTG_HCINT_NAK) {
            c->res = c->type == EPTYP_INTR ? UH_NAK : (now - c->t0 < STEP_LIMIT_MS ? R_RETRY : UH_ERR);
            ch_halt(n);
        } else if (f & HCINT_ERRS) {
            s_errors++;
            /* control: 3 tries per transfer (p. 1330 "error count == 3");
             * interrupt: report it, the next poll is a new try anyway */
            c->res = (c->type != EPTYP_INTR && ++c->errs < 3u) ? R_RETRY : UH_ERR;
            ch_halt(n);
        } else if (now - c->t0 > STEP_LIMIT_MS) {
            c->res = UH_ERR;                                /* device silent (unplugged mid-transfer) */
            ch_halt(n);
        }
        if (c->state == CS_RUN) return UH_BUSY;
        HC(n)->HCINT = f & ~USB_OTG_HCINT_CHH;              /* clear what we handled */
    }
    /* CS_HALT: wait for the core to confirm */
    f = HC(n)->HCINT;
    if (!(f & USB_OTG_HCINT_CHH)) {
        if (now - c->t_halt < HALT_LIMIT_MS) return UH_BUSY;
        s_errors++;                                         /* never confirmed: use it anyway */
    }
    HC(n)->HCINT = 0x7FFu;
    if (c->res == R_RETRY) {
        if (c->is_in) {                                     /* IN: same sizes, enable again */
            HC(n)->HCCHAR = (HC(n)->HCCHAR & ~USB_OTG_HCCHAR_CHDIS) | USB_OTG_HCCHAR_CHENA;
            c->state = CS_RUN;
        } else {
            ch_go(n);                                       /* OUT: program it again, rewrite the data */
        }
        return UH_BUSY;
    }
    c->state = CS_IDLE;
    return c->res;
}

/* ------------------------------------------------------------ transfer API (usb_hid.h) */
void usbh_ctrl_start(uint8_t dev, uint8_t mps0, const uint8_t setup[8], uint8_t *data)
{
    for (int i = 0; i < 8; i++) s_ctl.setup[i] = setup[i];
    s_ctl.dev = dev; s_ctl.mps0 = mps0; s_ctl.data = data;
    s_ctl.len = (uint16_t)(setup[6] | (setup[7] << 8));
    s_ctl.got = 0;
    s_ctl.stage = C_SETUP;
    /* SETUP stage: the 8 request bytes with PID SETUP (HCTSIZ.DPID = 3, RM0090 p. 1332) */
    ch_start(CH_CTRL_OUT, dev, 0, EPTYP_CTRL, 0, mps0, PID_SETUP, 0, s_ctl.setup, 8);
}

int usbh_ctrl_poll(uint16_t *got)
{
    if (s_ctl.stage == C_IDLE) return UH_ERR;
    uint8_t n = s_ctl.stage == C_SETUP || (s_ctl.stage == C_STATUS && s_ctl.len) ? CH_CTRL_OUT : CH_CTRL_IN;
    int r = ch_poll(n);
    if (r == UH_BUSY) return UH_BUSY;
    if (r != UH_OK) { s_ctl.stage = C_IDLE; return r; }
    switch (s_ctl.stage) {
    case C_SETUP:
        if (s_ctl.len) {                                    /* data IN stage starts with DATA1 */
            s_ctl.stage = C_DATA;
            ch_start(CH_CTRL_IN, s_ctl.dev, 0, EPTYP_CTRL, 1, s_ctl.mps0, PID_DATA1, s_ctl.data, 0, s_ctl.len);
        } else {                                            /* no data: status is an IN zero-length packet */
            s_ctl.stage = C_STATUS;
            ch_start(CH_CTRL_IN, s_ctl.dev, 0, EPTYP_CTRL, 1, s_ctl.mps0, PID_DATA1, 0, 0, 0);
        }
        return UH_BUSY;
    case C_DATA:
        s_ctl.got = s_ch[CH_CTRL_IN].got > s_ctl.len ? s_ctl.len : s_ch[CH_CTRL_IN].got;
        s_ctl.stage = C_STATUS;                             /* status after IN data: OUT zero-length, DATA1 */
        ch_start(CH_CTRL_OUT, s_ctl.dev, 0, EPTYP_CTRL, 0, s_ctl.mps0, PID_DATA1, 0, 0, 0);
        return UH_BUSY;
    default:                                                /* C_STATUS */
        s_ctl.stage = C_IDLE;
        *got = s_ctl.got;
        return UH_OK;
    }
}

void usbh_intr_open(uint8_t pipe, uint8_t dev, uint8_t ep, uint8_t mps)
{
    if (pipe > 1u) return;
    s_pipe[pipe].dev = dev; s_pipe[pipe].ep = ep; s_pipe[pipe].mps = mps;
    s_pipe[pipe].pid = PID_DATA0;                           /* after SET_CONFIGURATION: DATA0 (USB 2.0 9.1.1.5, p. 271) */
    s_pipe[pipe].open = 1;
}

void usbh_intr_start(uint8_t pipe, uint8_t *buf)
{
    if (pipe > 1u || !s_pipe[pipe].open) return;
    ch_start(CH_INTR(pipe), s_pipe[pipe].dev, s_pipe[pipe].ep, EPTYP_INTR, 1, s_pipe[pipe].mps,
             s_pipe[pipe].pid, buf, 0, s_pipe[pipe].mps);
}

int usbh_intr_poll(uint8_t pipe, uint16_t *got)
{
    if (pipe > 1u) return UH_ERR;
    int r = ch_poll(CH_INTR(pipe));
    if (r == UH_OK) {
        s_pipe[pipe].pid = s_pipe[pipe].pid == PID_DATA0 ? PID_DATA1 : PID_DATA0;   /* toggle per packet */
        *got = s_ch[CH_INTR(pipe)].got;
    }
    return r;
}

void usbh_xfer_abort(void)
{
    for (uint8_t n = 0; n < N_CH; n++) {
        if (s_ch[n].state != CS_IDLE && s_phase == PH_ON) {
            ch_halt(n);
            for (int k = 0; k < 2000 && !(HC(n)->HCINT & USB_OTG_HCINT_CHH); k++) rx_drain();  /* < ~1 ms */
            HC(n)->HCINT = 0x7FFu;
        }
        s_ch[n].state = CS_IDLE;
    }
    s_ctl.stage = C_IDLE;
    s_pipe[0].open = s_pipe[1].open = 0;
}

/* ------------------------------------------------------------ power */
void usbh_start(void)
{
    if (s_phase != PH_OFF) return;
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
    RCC->AHB2RSTR |= RCC_AHB2RSTR_OTGFSRST;
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_OTGFSRST;
    gpio_af(PIN_USB_DM, 10u, GPIO_SPEED_HIGH);
    gpio_af(PIN_USB_DP, 10u, GPIO_SPEED_HIGH);

    NVIC_DisableIRQ(OTG_FS_IRQn);                   /* polled: no interrupt in host mode */
    OTG->GAHBCFG &= ~USB_OTG_GAHBCFG_GINT;
    OTG->GUSBCFG |= USB_OTG_GUSBCFG_PHYSEL;         /* embedded full-speed PHY */
    if (wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL) == 0) {
        OTG->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;      /* core soft reset */
        (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_CSRST);
    }
    /* transceiver on; VBUS sensing off: our 5 V comes from a switch that
     * usb_port.c controls, not from the OTG_FS VBUS pin */
    OTG->GCCFG = USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS;
    OTG->GUSBCFG = (OTG->GUSBCFG & ~(USB_OTG_GUSBCFG_FDMOD | USB_OTG_GUSBCFG_TRDT)) |
                   USB_OTG_GUSBCFG_FHMOD | (6u << USB_OTG_GUSBCFG_TRDT_Pos);
    for (uint8_t n = 0; n < N_CH; n++) s_ch[n].state = CS_IDLE;
    s_ctl.stage = C_IDLE;
    s_pipe[0].open = s_pipe[1].open = 0;
    s_t_phase = millis();
    s_phase = PH_MODE_WAIT;
    s_port = P_WAIT;
    s_low = 0;
    LOGI("usbh", "host mode on");
}

/* Host init (RM0090 34.17.2, p. 1324), after the 25 ms mode switch. */
static void host_init(void)
{
    PCGCCTL = 0;                                    /* PHY clock running */
    HOST->HCFG = (HOST->HCFG & ~USB_OTG_HCFG_FSLSPCS) | (1u << USB_OTG_HCFG_FSLSPCS_Pos);   /* 48 MHz */
    HOST->HFIR = 48000u;                            /* 1 ms frames at 48 MHz */
    OTG->GRXFSIZ = RX_WORDS;
    OTG->DIEPTXF0_HNPTXFSIZ = (NPTX_WORDS << 16) | RX_WORDS;                    /* depth | start */
    OTG->HPTXFSIZ = (PTX_WORDS << 16) | (RX_WORDS + NPTX_WORDS);
    flush_fifos();
    for (uint8_t n = 0; n < 8u; n++) { HC(n)->HCINT = 0xFFFFFFFFu; HC(n)->HCINTMSK = 0; }
    HOST->HAINTMSK = 0;
    OTG->GINTMSK = 0;                               /* everything polled */
    OTG->GINTSTS = 0xBFFFFFFFu;
    HPRT = hprt_rw() | USB_OTG_HPRT_PPWR;           /* port power (the real 5 V: usb_port.c) */
    s_phase = PH_ON;
}

void usbh_stop(void)
{
    if (s_phase == PH_OFF) return;
    usbh_xfer_abort();
    if (s_phase == PH_ON) HPRT = hprt_rw() & ~USB_OTG_HPRT_PPWR;
    OTG->GCCFG = 0;                                 /* transceiver off */
    RCC->AHB2ENR &= ~RCC_AHB2ENR_OTGFSEN;
    gpio_in(PIN_USB_DM, 0);
    gpio_in(PIN_USB_DP, 0);
    s_phase = PH_OFF;
    s_port = P_WAIT;
    LOGI("usbh", "host mode off");
}

int usbh_running(void)      { return s_phase != PH_OFF; }
int usbh_device_ready(void) { return s_phase == PH_ON && s_port == P_READY; }
int usbh_low_speed(void)    { return s_low; }
uint32_t usbh_errors(void)  { return s_errors; }

/* ------------------------------------------------------------ port */
static void port_reset_start(uint32_t now)
{
    HPRT = hprt_rw() | USB_OTG_HPRT_PRST;           /* SE0 on the bus */
    s_t_port = now;
    s_port = P_RESET;
}

int usbh_port_poll(uint32_t now)
{
    if (s_phase == PH_OFF) return USBH_EV_NONE;
    if (s_phase == PH_MODE_WAIT) {
        if (now - s_t_phase < 30u) return USBH_EV_NONE;     /* 25 ms after FHMOD */
        host_init();
    }
    uint32_t h = HPRT;
    if (h & (USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG))     /* acknowledge changes */
        HPRT = (h & ~HPRT_W1C) | (h & (USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG));
    int connected = (h & USB_OTG_HPRT_PCSTS) != 0;

    if (!connected && s_port != P_WAIT) {           /* unplugged at any stage */
        int was_ready = s_port == P_READY;
        usbh_xfer_abort();
        if (s_port == P_RESET) HPRT = hprt_rw() & ~USB_OTG_HPRT_PRST;
        s_port = P_WAIT;
        if (was_ready) LOGI("usbh", "device unplugged");
        return was_ready ? USBH_EV_DETACHED : USBH_EV_NONE;
    }
    switch (s_port) {
    case P_WAIT:
        if (connected) { s_t_port = now; s_port = P_DEBOUNCE; s_resets = 0; }
        break;
    case P_DEBOUNCE:                                /* TATTDB: 100 ms (USB 2.0 p. 178) */
        if (now - s_t_port >= 100u) port_reset_start(now);
        break;
    case P_RESET:                                   /* TDRSTR: >= 50 ms from a root port (p. 181) */
        if (now - s_t_port >= 60u) {
            HPRT = hprt_rw() & ~USB_OTG_HPRT_PRST;
            s_t_port = now;
            s_port = P_ENABLE;
        }
        break;
    case P_ENABLE:
        if (h & USB_OTG_HPRT_PENA) {
            uint32_t spd = (h & USB_OTG_HPRT_PSPD) >> USB_OTG_HPRT_PSPD_Pos;   /* 1 full, 2 low */
            uint32_t want = spd == 2u ? 2u : 1u;                               /* FSLSPCS 6 / 48 MHz */
            s_low = spd == 2u;
            HOST->HFIR = s_low ? 6000u : 48000u;
            if (((HOST->HCFG & USB_OTG_HCFG_FSLSPCS) >> USB_OTG_HCFG_FSLSPCS_Pos) != want) {
                /* PHY clock must match the device speed; changing it needs a
                 * new port reset (RM0090 34.17.2 step 11) */
                HOST->HCFG = (HOST->HCFG & ~USB_OTG_HCFG_FSLSPCS) | (want << USB_OTG_HCFG_FSLSPCS_Pos);
                if (++s_resets > 3u) { s_port = P_GIVEUP; break; }
                port_reset_start(now);
                break;
            }
            s_t_port = now;
            s_port = P_RECOVER;
            LOGI("usbh", "%s-speed device", s_low ? "low" : "full");
        } else if (now - s_t_port > 200u) {         /* port did not enable: reset again */
            if (++s_resets > 3u) { s_port = P_GIVEUP; LOGE("usbh", "port does not enable"); break; }
            port_reset_start(now);
        }
        break;
    case P_RECOVER:                                 /* TRSTRCY: 10 ms (p. 179) + margin */
        if (now - s_t_port >= 20u) { s_port = P_READY; return USBH_EV_ATTACHED; }
        break;
    default:                                        /* P_READY, P_GIVEUP: until unplugged */
        break;
    }
    return USBH_EV_NONE;
}
