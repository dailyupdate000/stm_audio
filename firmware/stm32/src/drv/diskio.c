/* diskio.c -- FatFs media glue (third_party/fatfs/diskio.h) for the SPI SD card.
 * diskio.c —— 用于 SPI SD 卡的 FatFs 存储介质接口层（third_party/fatfs/diskio.h）。
 *
 * FatFs calls these six functions; each one is a thin wrapper around
 * drv/sdcard.c. Only physical drive 0 exists (pdrv != 0 is rejected).
 * Called from the main loop only (FatFs is not re-entrant here; never call
 * f_read/f_write from an interrupt).
 * FatFs 调用这六个函数；每个都是对 drv/sdcard.c 的薄封装。只存在物理驱动器 0
 * （pdrv != 0 会被拒绝）。只能在主循环中调用（此处 FatFs 不可重入；
 * 切勿在中断中调用 f_read/f_write）。
 *
 * Sector size is fixed at 512 bytes: SDHC/SDXC always use 512, and sd_init()
 * forces 512 on old SDSC cards with CMD16.
 * 扇区大小固定为 512 字节：SDHC/SDXC 总是使用 512，而对于旧的 SDSC 卡，
 * sd_init() 会用 CMD16 强制设为 512。
 *
 * HINT: "no FAT card" in the log with a card inserted -> first check that
 * disk_status() sees the card (PC4 SD_DETECT must read low), then log
 * the sd_init() return code: -2 = no answer to CMD0 (wiring/CS),
 * -4/-6 = card never left idle (power), -3 = card rejected the 3.3 V check,
 * -8 = card size (CSD) unreadable.
 * 提示：已插卡但日志显示 "no FAT card" -> 先检查 disk_status() 是否检测到卡
 * （PC4 SD_DETECT 必须读到低电平），然后记录 sd_init() 的返回码：
 * -2 = CMD0 无应答（接线/CS），-4/-6 = 卡始终未退出空闲状态（供电），
 * -3 = 卡拒绝了 3.3 V 电压检查，-8 = 无法读取卡容量（CSD）。
 */
#include "ff.h"
#include "diskio.h"
#include "sdcard.h"
#include "rtc.h"

/* STA_NOINIT tells FatFs to call disk_initialize() before using the drive. */
/* STA_NOINIT 告诉 FatFs 在使用驱动器之前先调用 disk_initialize()。 */
DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv) return STA_NOINIT;
    if (!sd_present()) return STA_NODISK | STA_NOINIT;
    return sd_is_ready() ? 0 : STA_NOINIT;
}

/* Runs the full SD init sequence (blocking, up to ~1 s for a slow card). */
/* 执行完整的 SD 初始化流程（阻塞，慢速卡最长约 1 s）。 */
DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv) return STA_NOINIT;
    if (!sd_present()) return STA_NODISK | STA_NOINIT;
    return sd_init() == 0 ? 0 : STA_NOINIT;
}

/* sector = LBA in 512-byte units; sdcard.c converts to a byte address for SDSC. */
/* sector = 以 512 字节为单位的 LBA；对于 SDSC，sdcard.c 会将其转换为字节地址。 */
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
 * GET_BLOCK_SIZE = erase block in sectors; 1 = "unknown", only used by f_mkfs.
 * CTRL_SYNC 等待卡完成内部写入（忙 = MISO 为低电平）。
 * GET_BLOCK_SIZE = 以扇区为单位的擦除块大小；1 = “未知”，仅 f_mkfs 使用。 */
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
 * files show the RTC default date (see rtc_init()).
 * 卡上新建文件（录音、stats.csv）的时间戳。
 * FAT 打包格式：bits 31..25 为 年-1980，24..21 为月，20..16 为日，
 * 15..11 为时，10..5 为分，4..0 为 秒/2。若 RTC 从未设置过，
 * 文件将显示 RTC 的默认日期（见 rtc_init()）。 */
DWORD get_fattime(void)
{
    rtc_time_t t;
    rtc_get(&t);
    return ((DWORD)(t.year - 1980u) << 25) | ((DWORD)t.month << 21) | ((DWORD)t.day << 16) |
           ((DWORD)t.hour << 11) | ((DWORD)t.min << 5) | ((DWORD)t.sec >> 1);
}
