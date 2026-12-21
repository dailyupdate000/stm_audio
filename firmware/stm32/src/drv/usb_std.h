/*
 * usb_std.h -- USB descriptors and control requests (endpoint 0) for the
 * "USB drive" feature. Hardware independent: it only decides WHAT to answer.
 * drv/usb_otg.c (STM32 registers) calls usb_std_setup() for every SETUP
 * packet and carries out the reply; tests/host/test_main.c calls it directly.
 *
 * The device is one USB Mass Storage interface (class 0x08, SCSI transparent
 * command set 0x06, Bulk-Only Transport 0x50) with two bulk endpoints:
 *     EP1 IN  (0x81) 64 bytes   device -> computer
 *     EP1 OUT (0x01) 64 bytes   computer -> device
 * Full speed (12 Mbit/s) only. Every computer OS has a built-in driver for
 * this class, so no driver or app is needed on the laptop.
 *
 * References: USB 2.0 spec chapter 9 (standard requests, descriptors);
 * USB Mass Storage Class Bulk-Only Transport 1.0 section 3 (class requests).
 */
#ifndef USB_STD_H
#define USB_STD_H

#include <stdint.h>

#define USB_EP0_SIZE        64u
#define USB_BULK_SIZE       64u         /* full-speed bulk maximum */
#define USB_EP_MSC_IN       0x81u
#define USB_EP_MSC_OUT      0x01u

/* Vendor / product ID. 0x1209:0x0001 is the pid.codes *test* ID: fine for
 * your own use (the OS loads its standard mass-storage driver by class, not
 * by ID). If you sell or publish the hardware, request a free PID for open
 * hardware at https://pid.codes and change USB_PID. */
#define USB_VID             0x1209u
#define USB_PID             0x0001u

/* What the hardware layer must do with a SETUP packet. */
typedef enum {
    USBC_STALL = 0,     /* unsupported request: STALL the data/status stage   */
    USBC_DATA_IN,       /* send data[0..len) (already clipped to wLength)      */
    USBC_STATUS         /* no data stage: send the zero-length status packet   */
} usbc_kind_t;

/* Side effect to apply (on top of the reply). */
typedef enum {
    USBA_NONE = 0,
    USBA_SET_ADDRESS,   /* arg = new address (STM32 OTG: write it BEFORE the status stage) */
    USBA_SET_CONFIG,    /* arg = 0 (unconfigure) or 1 (open the bulk endpoints)           */
    USBA_CLEAR_HALT,    /* arg = endpoint address (0x81 / 0x01)                           */
    USBA_SET_HALT,      /* arg = endpoint address                                         */
    USBA_MSC_RESET      /* Bulk-Only Mass Storage Reset: restart the transport            */
} usba_action_t;

typedef struct {
    usbc_kind_t   kind;
    const uint8_t *data;
    uint16_t      len;
    usba_action_t action;
    uint8_t       arg;
} usb_ctrl_t;

/* Endpoint halt state the layer reports in GET_STATUS; the hardware layer
 * keeps it up to date (usb_otg.c sets it when it stalls an endpoint). */
typedef struct {
    uint8_t config;         /* 0 = not configured, 1 = configured          */
    uint8_t halt_in;        /* EP1 IN stalled                              */
    uint8_t halt_out;       /* EP1 OUT stalled                             */
} usb_std_state_t;

/* serial: 1..24 characters (A-Z, 0-9); the Bulk-Only spec asks for at least
 * 12 hex digits. usb_otg.c passes the STM32 unique ID as 24 hex digits. */
void usb_std_init(const char *serial);

/* Decode one SETUP packet (8 bytes, little endian) and say what to do.
 * st is read for GET_STATUS / GET_CONFIGURATION; it is not changed here. */
void usb_std_setup(const uint8_t setup[8], const usb_std_state_t *st, usb_ctrl_t *out);

#endif
