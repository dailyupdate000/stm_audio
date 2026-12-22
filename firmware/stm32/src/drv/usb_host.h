/*
 * usb_host.h -- STM32F4 (F429 PCB / F407 Discovery) USB OTG_FS peripheral in HOST mode, for a USB
 * keyboard or mouse (drv/usb_hid.c decides what to send).
 *
 * The same peripheral and pins as the USB drive (drv/usb_otg.c, device
 * mode): PA11 = D-, PA12 = D+. Only one of the two runs at a time;
 * drv/usb_port.c decides which (cable type) and switches the 5 V.
 *
 * Polled from the main loop, no interrupt: keyboards and mice send a few
 * 8-byte reports per second, a main-loop pass takes ~1-3 ms, so polling is
 * fast enough and cannot disturb the audio interrupts. The peripheral's
 * interrupt stays disabled in host mode.
 *
 * What it does:
 *   port:      wait for a device (PCSTS), 100 ms debounce, 60 ms bus
 *              reset, read its speed, set the PHY clock for low speed
 *              (6 MHz) or full speed (48 MHz), 20 ms recovery -> ready
 *   transfers: control (SETUP / DATA IN / STATUS) and interrupt IN, the
 *              usbh_*() functions declared in usb_hid.h
 *
 * Channels (OTG_FS has 8, RM0090 34.6.3 p. 1241): 0 = control OUT (SETUP, status
 * OUT), 1 = control IN (data, status IN), 2 / 3 = interrupt IN pipes 0 / 1.
 *
 * Sources: RM0090 rev 23 (docs/datasheets/RM0090_STM32F407_reference_
 * manual.pdf, page = PDF page) section 34.17.2 host initialization
 * (p. 1324), 34.17.4 host programming model (pp. 1325-1341), FIFO sizes
 * 34.12 (pp. 1248-1249), registers
 * HCFG / HFIR (p. 1280), HPRT (pp. 1283-1285), HCCHAR (p. 1286), HCINT
 * (p. 1287), HCTSIZ (p. 1289), GRXSTSR host format (p. 1274).
 * USB 2.0 7.1.7.3 / 7.1.7.5 timings (attach debounce 100 ms p. 178,
 * root-port reset >= 50 ms p. 181, reset recovery 10 ms p. 179).
 * Explained with pictures: docs/usb_keyboard.md sections 4-5.
 */
#ifndef USB_HOST_H
#define USB_HOST_H

#include <stdint.h>

/* usbh_port_poll() results */
enum { USBH_EV_NONE = 0, USBH_EV_ATTACHED = 1, USBH_EV_DETACHED = -1 };

void usbh_start(void);          /* peripheral on as host (the 5 V is switched by usb_port.c) */
void usbh_stop(void);           /* peripheral off, pins released */
int  usbh_running(void);
int  usbh_port_poll(uint32_t now_ms);   /* every main-loop pass: USBH_EV_xxx once per change */
int  usbh_device_ready(void);   /* a device is attached, reset and addressable */
int  usbh_low_speed(void);      /* 1 = 1.5 Mbit/s device, 0 = 12 Mbit/s */
uint32_t usbh_errors(void);     /* transfer errors since start (console) */

#endif
