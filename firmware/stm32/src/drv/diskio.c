/* diskio.c -- FatFs media glue (third_party/fatfs/diskio.h) for the SPI SD card.
 *
 * FatFs calls these six functions; each one is a thin wrapper around
 * drv/sdcard.c. Only physical drive 0 exists (pdrv != 0 is rejected).
 * Called from the main loop only (FatFs is not re-entrant here; never call
 * f_read/f_write from an interrupt).
 *
 * Sector size is fixed at 512 bytes: SDHC/SDXC always use 512, and sd_init()
 * forces 512 on old SDSC cards with CMD16.
 *
 * HINT: "no FAT card" in the log with a card inserted -> first check that
 * disk_status() sees the card (PC4 SD_DETECT must read low), then log
 * the sd_init() return code: -2 = no answer to CMD0 (wiring/CS),
 * -4/-6 = card never left idle (power), -3 = card rejected the 3.3 V check,
 * -8 = card size (CSD) unreadable.
 */
#include "ff.h"
#include "diskio.h"
#include "sdcard.h"
#include "rtc.h"

/* STA_NOINIT tells FatFs to call disk_initialize() before using the drive. */
DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv) return STA_NOINIT;
    if (!sd_present()) return STA_NODISK | STA_NOINIT;
    return sd_is_ready() ? 0 : STA_NOINIT;
}

/* Runs the full SD init sequence (blocking, up to ~1 s for a slow card). */
DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv) return STA_NOINIT;
    if (!sd_present()) return STA_NODISK | STA_NOINIT;
    return sd_init() == 0 ? 0 : STA_NOINIT;
}

/* sector = LBA in 512-byte units; sdcard.c converts to a byte address for SDSC. */
DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv || !sd_is_ready()) return RES_NOTRDY;
    return sd_read(buff, (uint32_t)sector, count) == 0 ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv || !sd_is_ready()) return RES_NOTRDY;
    return sd_write(buff, (uint32_t)sector, count) == 0 ? RES_OK : RES_ERROR;
}

/* CTRL_SYNC waits until the card has finished its internal write (busy = MISO low).
 * GET_BLOCK_SIZE = erase block in sectors; 1 = "unknown", only used by f_mkfs. */
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv || !sd_is_ready()) return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:        return sd_sync() == 0 ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT: *(LBA_t *)buff = sd_sector_count(); return RES_OK;
    case GET_SECTOR_SIZE:  *(WORD *)buff = 512; return RES_OK;
    case GET_BLOCK_SIZE:   *(DWORD *)buff = 1; return RES_OK;
    default:               return RES_PARERR;
    }
}

/* Timestamp for files created on the card (recordings, stats.csv).
 * FAT packed format: bits 31..25 year-1980, 24..21 month, 20..16 day,
 * 15..11 hour, 10..5 minute, 4..0 seconds/2. If the RTC was never set the
 * files show the RTC default date (see rtc_init()). */
DWORD get_fattime(void)
{
    rtc_time_t t;
    rtc_get(&t);
    return ((DWORD)(t.year - 1980u) << 25) | ((DWORD)t.month << 21) | ((DWORD)t.day << 16) |
           ((DWORD)t.hour << 11) | ((DWORD)t.min << 5) | ((DWORD)t.sec >> 1);
}
