/*
 * usb_otg.h -- STM32F4 (F429 PCB / F407 Discovery) USB OTG_FS peripheral in device mode, as a USB
 * drive (mass storage, drv/usb_msc.c) for copying audio from a computer.
 *
 * Pins: PA11 = D-, PA12 = D+ (AF10), 48 MHz USB clock from PLLQ (clock.c).
 * VBUS (5 V from the cable) is read on a plain GPIO through a divider
 * (PCB: PA8, Discovery: PA9) instead of the peripheral's own VBUS sensing,
 * so PA9 stays free for the debug UART on the PCB.
 *
 * Life cycle (all from the main loop, usb_poll()):
 *   cable in (VBUS high 50 ms) and usb_enable(1)
 *       -> peripheral on, D+ pull-up on: the computer enumerates us
 *          (all of that runs in OTG_FS_IRQHandler, even while audio plays)
 *       -> SET_CONFIGURATION: usb_configured() = 1; the app then hands the
 *          card over (msc_set_medium(1)) and shows the USB screen
 *   cable out, or usb_enable(0)
 *       -> D+ pull-up off (the computer sees the drive vanish), peripheral off
 *
 * A wall charger also gives VBUS but never configures the device, so
 * charging alone does not interrupt playback.
 */
#ifndef USB_OTG_H
#define USB_OTG_H

#include <stdint.h>

void usb_init(void);            /* pins only; the peripheral starts when VBUS appears */
void usb_poll(void);            /* main loop: VBUS, connect / disconnect, mass storage */
void usb_enable(int on);        /* 0 = stay disconnected (charge only) even with a cable */
void usb_shutdown(void);        /* power-off path: peripheral off at once */

int  usb_vbus(void);            /* cable with 5 V present (debounced) */
int  usb_connected(void);       /* peripheral running, pull-up on */
int  usb_configured(void);      /* a computer has set us up: the USB drive is in use */
int  usb_suspended(void);       /* computer asleep / port suspended */

#endif
