/*
 * usb_port.h -- who owns the USB port: a computer (USB drive) or a
 * keyboard / mouse (we are the host and give it 5 V).
 *
 *   cable                          what we see                   role
 *   ---------------------------    --------------------------    ----------------
 *   USB-C to computer / charger    TUSB320 "attached as sink"    DEVICE (usb_otg.c)
 *   USB-C OTG adapter + keyboard   TUSB320 ID pin low            HOST   (usb_host.c)
 *   Discovery: micro-B cable       CN5 ID (PA10) floating, high  DEVICE
 *   Discovery: OTG adapter         CN5 ID (PA10) grounded, low   HOST
 *
 * In the HOST role this file switches the 5 V on (PCB: charger off, boost
 * on, power switch on; Discovery: the board's own STMPS2141 via PC0),
 * watches the switch's over-current flag and feeds usb_hid.c. In the
 * DEVICE role it simply runs the USB drive like before.
 *
 * Safety rules (docs/usb_keyboard.md section 3):
 *   - never switch our 5 V on while VBUS is already there (someone else
 *     powers the cable: a computer, a charger, a powered OTG Y-cable)
 *   - charger off BEFORE the boost goes on, back on after it is off
 *   - over-current (STMPS2141 limit 0.6-1.0 A, short circuit): 5 V off
 *     at once, stays off until the adapter is unplugged
 *   - every pin's reset state (MCU off, firmware crashed) = the old
 *     behaviour: sink only, charging, no 5 V out
 */
#ifndef USB_PORT_H
#define USB_PORT_H

#include <stdint.h>

typedef enum {
    USBP_DEVICE = 0,        /* USB drive side (or nothing plugged) */
    USBP_HOST,              /* keyboard / mouse side, 5 V on */
    USBP_FAULT,             /* over-current: 5 V off until unplugged */
} usbp_role_t;

void        usb_port_init(void);
/* Main loop, every pass. drive_ok = USB drive allowed (setting, not held
 * after an eject); keys_ok = USB keyboard / mouse allowed (setting). */
void        usb_port_poll(uint32_t now_ms, int drive_ok, int keys_ok);
void        usb_port_shutdown(void);        /* power off: everything off now */

usbp_role_t usb_port_role(void);
int         usb_port_ext_vbus(void);        /* host role but 5 V came from elsewhere */
const char *usb_port_tc_state(void);        /* PCB: TUSB320 state for the console ("" on Discovery) */

#endif
