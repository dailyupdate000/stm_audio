/*
 * usb_msc.h -- USB Mass Storage, Bulk-Only Transport (BOT) + SCSI commands:
 * the computer sees the microSD card as a USB drive.
 *
 * Every exchange with the computer is
 *     CBW (31-byte command block, computer -> device, bulk OUT)
 *     optional data (sectors or a small reply, either direction)
 *     CSW (13-byte status, device -> computer, bulk IN)
 * The computer's file system (FAT32 driver of Windows / macOS / Linux) works
 * on raw 512-byte sectors; this device never looks inside the file system
 * while the computer owns the card. That is why the app unmounts FatFs
 * first (app.c, USB mode): two file system drivers writing one card at the
 * same time would corrupt it.
 *
 * Runs in the main loop (msc_poll), never in the USB interrupt, because SD
 * reads/writes block for up to tens of milliseconds.
 *
 * References: USB Mass Storage Class Bulk-Only Transport 1.0 (CBW/CSW,
 * the "13 cases" of host/device length mismatch, reset recovery);
 * SCSI SPC-3 / SBC-2 (INQUIRY, REQUEST SENSE, READ(10), ...).
 */
#ifndef USB_MSC_H
#define USB_MSC_H

#include <stdint.h>

#define MSC_BLOCK           512u
#define MSC_BUF_BYTES       2048u       /* 4 sectors per SD call (CMD18/CMD25 multi-block) */

/* ---- bulk endpoint access: drv/usb_otg.c on the target, a fake in the host tests ---- */
void usbd_out_start(uint8_t *buf, uint32_t len);   /* receive up to len bytes on EP1 OUT          */
int  usbd_out_done(uint32_t *got);                 /* 1 (once) when that transfer has finished    */
void usbd_in_start(const uint8_t *buf, uint32_t len); /* send len bytes on EP1 IN (buf stays valid) */
int  usbd_in_done(void);                           /* 1 (once) when the IN transfer has finished  */
void usbd_stall(uint8_t ep);                       /* 0x81 or 0x01: halt until the host clears it */
int  usbd_halted(uint8_t ep);
void usbd_abort(void);                             /* cancel both EP1 transfers                   */

/* ---- called by the USB layer ---- */
void msc_reset(void);               /* bus reset, SET_CONFIGURATION or class reset; interrupt-safe */
int  msc_on_clear_halt(uint8_t ep); /* host clears a halt: 0 = refuse (keep stalled), 1 = clear   */

/* ---- called by the app ---- */
void     msc_set_medium(int on);    /* 1: the card belongs to the computer; 0: "no medium" */
int      msc_poll(void);            /* main loop; returns 1 if it did something            */
int      msc_ejected(void);         /* computer ejected the drive since msc_set_medium(1)  */
uint32_t msc_kib_read(void);        /* statistics since msc_set_medium(1)                  */
uint32_t msc_kib_written(void);
uint32_t msc_commands(void);        /* commands handled (changes = activity)               */

#endif
