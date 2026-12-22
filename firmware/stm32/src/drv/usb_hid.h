/*
 * usb_hid.h -- USB keyboard and mouse support (HID class, host side).
 *
 * The USB-C port (PCB) or the micro-USB port CN5 (Discovery) can work the
 * other way round: Audio Buddy is the USB *host* and a normal USB keyboard
 * or mouse (or the little 2.4 GHz receiver of a wireless set) is the device.
 * Key presses and mouse clicks then control the player like the buttons do
 * (app.c, "USB keyboard and mouse").
 *
 * This file is the portable part, plain C with no registers:
 *   1. enumeration: ask the device what it is (descriptors), give it an
 *      address, pick its keyboard / mouse interfaces, switch it on
 *      (USB 2.0 chapter 9, HID 1.11 chapter 7)
 *   2. reports: read the interrupt IN endpoint every few ms and turn the
 *      bytes into key / button / wheel events (HID 1.11 appendix B, and a
 *      small report-descriptor parser for mice, HID 1.11 6.2.2)
 * The register work (OTG_FS host channels, port reset, low speed) is in
 * drv/usb_host.c; the PC tests (tests/host/test_hid.c) replace it with fake
 * keyboards and mice.
 *
 * Supported: boot-protocol keyboards (every PC keyboard: BIOS setups need
 * it), mice with or without a wheel, wireless receivers with a keyboard and
 * a mouse interface, low speed (1.5 Mbit/s, most keyboards and mice) and
 * full speed (12 Mbit/s). Not supported: USB hubs (also the hub inside some
 * keyboards), Bluetooth keyboards (the BT module can only be a keyboard
 * itself, docs/usb_keyboard.md section 1), keyboard LEDs (Caps Lock stays
 * dark), consumer-control keys (volume / media keys).
 *
 * Sources (docs/datasheets/, page = PDF page):
 *   USB_2.0_specification.pdf (inside the usb.org zip of the offline kit;
 *     chapter 9: standard requests table 9-3, descriptor layouts 9.6)
 *   USB_HID_1.11_specification.pdf: HID descriptor 6.2.1 (p. 32), report
 *     descriptor items 6.2.2 (pp. 33-55), class requests 7.2 (pp. 61-64,
 *     codes on p. 61), boot keyboard / mouse reports appendix B (pp. 69-71)
 *   USB_HID_Usage_Tables_1.5.pdf: Generic Desktop page (X 0x30, Y 0x31,
 *     Wheel 0x38, p. 33), keyboard usage IDs chapter 10 (pp. 89-92)
 * Explained with pictures: docs/usb_keyboard.md.
 */
#ifndef USB_HID_H
#define USB_HID_H

#include <stdint.h>

/* ---- transfer results (usb_host.c and the test fake) ---- */
enum {
    UH_BUSY  = 0,               /* still running: poll again                  */
    UH_OK    = 1,               /* done; *got = bytes received                */
    UH_NAK   = 2,               /* interrupt IN: the device had nothing new   */
    UH_STALL = -1,              /* the device refused the request (STALL)     */
    UH_ERR   = -2,              /* no answer / CRC / timeout / unplugged      */
};

/* ---- transfer layer: drv/usb_host.c on the target, a fake in the host tests ----
 * Non-blocking: *_start() queues the transfer, *_poll() is called every
 * main-loop pass until it returns something other than UH_BUSY. */
/* Control transfer to device address dev (0 before SET_ADDRESS) whose
 * endpoint 0 takes mps0-byte packets. setup = the 8-byte SETUP packet; its
 * wLength (bytes 6-7) is the data stage length; data receives an IN data
 * stage (the only kind used here) and must hold wLength bytes. */
void usbh_ctrl_start(uint8_t dev, uint8_t mps0, const uint8_t setup[8], uint8_t *data);
int  usbh_ctrl_poll(uint16_t *got);
/* Interrupt IN pipe 0 or 1: endpoint ep (1..15) of device dev, packets of
 * up to mps bytes. open() resets the data toggle to DATA0. start() asks for
 * one packet (buf must hold mps bytes); poll() says UH_OK (new report),
 * UH_NAK (nothing new), UH_STALL or UH_ERR. */
void usbh_intr_open(uint8_t pipe, uint8_t dev, uint8_t ep, uint8_t mps);
void usbh_intr_start(uint8_t pipe, uint8_t *buf);
int  usbh_intr_poll(uint8_t pipe, uint16_t *got);
void usbh_xfer_abort(void);     /* stop every transfer (unplug, give up) */

/* ---- events for the app ---- */
enum {
    HID_EV_KEY_DOWN = 1,        /* code = HID key usage (0x04 'a' .. 0x65), mods = modifier byte */
    HID_EV_KEY_REPEAT,          /* the last pressed key is still held (after 500 ms, every 80 ms) */
    HID_EV_KEY_UP,
    HID_EV_BTN_DOWN,            /* code = mouse button 1 left, 2 right, 3 middle, 4 back, 5 forward */
    HID_EV_BTN_UP,
    HID_EV_WHEEL,               /* value = detents, + = away from you (up), - = towards you */
};
/* modifier byte (boot keyboard report byte 0, HID 1.11 appendix B.1) */
#define HID_MOD_LCTRL   0x01u
#define HID_MOD_LSHIFT  0x02u
#define HID_MOD_LALT    0x04u
#define HID_MOD_LGUI    0x08u
#define HID_MOD_RCTRL   0x10u
#define HID_MOD_RSHIFT  0x20u
#define HID_MOD_RALT    0x40u
#define HID_MOD_RGUI    0x80u
#define HID_MOD_SHIFT   (HID_MOD_LSHIFT | HID_MOD_RSHIFT)
#define HID_MOD_CTRL    (HID_MOD_LCTRL | HID_MOD_RCTRL)

/* keyboard usage IDs used by the app (HID Usage Tables 1.5 chapter 10,
 * pp. 90-92; letters run 0x04 'a' .. 0x1D 'z', digits 0x1E '1' .. 0x27 '0') */
#define HID_KEY_A           0x04u
#define HID_KEY_LETTER(c)   ((uint8_t)(HID_KEY_A + ((c) - 'a')))
#define HID_KEY_1           0x1Eu
#define HID_KEY_0           0x27u
#define HID_KEY_ENTER       0x28u
#define HID_KEY_ESC         0x29u
#define HID_KEY_BACKSPACE   0x2Au
#define HID_KEY_TAB         0x2Bu
#define HID_KEY_SPACE       0x2Cu
#define HID_KEY_MINUS       0x2Du   /* - and _ */
#define HID_KEY_EQUAL       0x2Eu   /* = and + */
#define HID_KEY_LBRACKET    0x2Fu   /* [ and { */
#define HID_KEY_RBRACKET    0x30u   /* ] and } */
#define HID_KEY_HOME        0x4Au
#define HID_KEY_PAGEUP      0x4Bu
#define HID_KEY_END         0x4Du
#define HID_KEY_PAGEDOWN    0x4Eu
#define HID_KEY_RIGHT       0x4Fu
#define HID_KEY_LEFT        0x50u
#define HID_KEY_DOWN        0x51u
#define HID_KEY_UP          0x52u
#define HID_KEY_KP_MINUS    0x56u
#define HID_KEY_KP_PLUS     0x57u
#define HID_KEY_KP_ENTER    0x58u

typedef struct {
    uint8_t type;               /* HID_EV_xxx */
    uint8_t code;               /* key usage or mouse button number */
    uint8_t mods;               /* modifier byte at the time of the event (keys) */
    int8_t  value;              /* wheel detents */
} hid_event_t;

typedef enum {
    HID_ST_NONE = 0,            /* nothing plugged in */
    HID_ST_ENUM,                /* asking the device what it is */
    HID_ST_READY,               /* keyboard and/or mouse working */
    HID_ST_FAILED,              /* not usable: hid_error() says why */
} hid_state_t;

/* ---- called by drv/usb_port.c ---- */
void hid_attach(uint32_t now_ms);   /* port reset done: a device waits at address 0 */
void hid_detach(void);              /* unplugged / 5 V off: forget it */
void hid_poll(uint32_t now_ms);     /* every main-loop pass */

/* ---- called by the app ---- */
int         hid_get_event(hid_event_t *ev);     /* 1 = *ev filled, 0 = queue empty */
hid_state_t hid_state(void);
int         hid_has_keyboard(void);
int         hid_has_mouse(void);
uint16_t    hid_vid(void);                      /* USB vendor / product ID of the device */
uint16_t    hid_pid(void);
const char *hid_error(void);                    /* why HID_ST_FAILED ("" otherwise) */
uint32_t    hid_reports(void);                  /* reports received (activity counter) */

/* ---- parsers, public for the PC tests ---- */
/* One HID interface found in a configuration descriptor. */
typedef struct {
    uint8_t  iface;             /* bInterfaceNumber */
    uint8_t  subclass;          /* 1 = boot interface */
    uint8_t  protocol;          /* boot protocol: 1 keyboard, 2 mouse, 0 none */
    uint8_t  ep;                /* interrupt IN endpoint number (1..15) */
    uint8_t  mps;               /* its wMaxPacketSize (<= 64) */
    uint8_t  interval;          /* its bInterval, ms */
    uint16_t rdesc_len;         /* report descriptor length (HID descriptor) */
} hid_iface_t;
/* Walk a configuration descriptor (with its interface, HID and endpoint
 * descriptors). Fills up to max HID interfaces that have an interrupt IN
 * endpoint; returns how many. *cfg_value = bConfigurationValue. */
int hid_parse_config(const uint8_t *d, uint16_t len, hid_iface_t *out, int max, uint8_t *cfg_value);

/* Where a mouse puts its buttons, X, Y and wheel inside its report. */
typedef struct {
    uint8_t  ok;                /* 1 = an X axis (relative) was found */
    uint8_t  report_id;         /* 0 = the device sends no report ID byte */
    uint16_t btn_bit[5];        /* bit offset of buttons 1..5, 0xFFFF = none */
    uint16_t x_bit, y_bit, w_bit;
    uint8_t  x_size, y_size, w_size;    /* bits; w_size 0 = no wheel */
} hid_mouse_map_t;
/* Read a report descriptor (HID 1.11 6.2.2) and find the mouse fields.
 * Returns 1 if the result is usable (m->ok). */
int hid_parse_mouse(const uint8_t *d, uint16_t len, hid_mouse_map_t *m);
/* The fixed boot-protocol mouse layout (HID 1.11 appendix B.2). */
void hid_boot_mouse_map(hid_mouse_map_t *m);

#endif
