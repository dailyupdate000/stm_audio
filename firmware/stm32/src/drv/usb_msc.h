/*
 * usb_msc.h -- USB Mass Storage, Bulk-Only Transport (BOT) + SCSI commands:
 * the computer sees the microSD card as a USB drive.
 * usb_msc.h —— USB 大容量存储（Mass Storage），仅批量传输（Bulk-Only Transport，BOT）
 * + SCSI 命令：电脑把 microSD 卡识别为一个 U盘。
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
 * 与电脑的每次交换都是：
 *     CBW（31 字节命令块，电脑 -> 设备，bulk OUT）
 *     可选的数据（扇区或一个小的应答，任一方向）
 *     CSW（13 字节状态，设备 -> 电脑，bulk IN）
 * 电脑的文件系统（Windows / macOS / Linux 的 FAT32 驱动）直接操作原始的 512 字节扇区；
 * 在电脑占有卡期间，本设备从不查看文件系统内部。这就是应用要先卸载 FatFs 的原因
 * （app.c，USB 模式）：两个文件系统驱动同时写同一张卡会把它损坏。
 *
 * Runs in the main loop (msc_poll), never in the USB interrupt, because SD
 * reads/writes block for up to tens of milliseconds.
 * 在主循环中运行（msc_poll），绝不在 USB 中断里运行，因为 SD 读写会阻塞长达数十毫秒。
 *
 * References: USB Mass Storage Class Bulk-Only Transport 1.0 (CBW/CSW,
 * the "13 cases" of host/device length mismatch, reset recovery);
 * SCSI SPC-3 / SBC-2 (INQUIRY, REQUEST SENSE, READ(10), ...).
 * 参考资料：USB Mass Storage Class Bulk-Only Transport 1.0（CBW/CSW、主机/设备长度不匹配的
 * "13 cases"、复位恢复）；SCSI SPC-3 / SBC-2（INQUIRY、REQUEST SENSE、READ(10) 等）。
 */
#ifndef USB_MSC_H
#define USB_MSC_H

#include <stdint.h>

#define MSC_BLOCK           512u
#define MSC_BUF_BYTES       2048u       /* 4 sectors per SD call (CMD18/CMD25 multi-block) / 每次 SD 调用 4 个扇区（CMD18/CMD25 多块） */

/* ---- bulk endpoint access: drv/usb_otg.c on the target, a fake in the host tests ---- */
/* 批量端点访问：目标板上由 drv/usb_otg.c 实现，主机测试中用一个假实现。 */
void usbd_out_start(uint8_t *buf, uint32_t len);   /* receive up to len bytes on EP1 OUT / 在 EP1 OUT 上最多接收 len 字节 */
int  usbd_out_done(uint32_t *got);                 /* 1 (once) when that transfer has finished / 该传输完成时返回 1（仅一次） */
void usbd_in_start(const uint8_t *buf, uint32_t len); /* send len bytes on EP1 IN (buf stays valid) / 在 EP1 IN 上发送 len 字节（buf 须保持有效） */
int  usbd_in_done(void);                           /* 1 (once) when the IN transfer has finished / IN 传输完成时返回 1（仅一次） */
void usbd_stall(uint8_t ep);                       /* 0x81 or 0x01: halt until the host clears it / 0x81 或 0x01：挂起（halt），直到主机清除 */
int  usbd_halted(uint8_t ep);
void usbd_abort(void);                             /* cancel both EP1 transfers / 取消两个 EP1 传输 */

/* ---- called by the USB layer ---- */
/* 由 USB 层调用 */
void msc_reset(void);               /* bus reset, SET_CONFIGURATION or class reset; interrupt-safe / 总线复位、SET_CONFIGURATION 或类复位；可在中断中安全调用 */
int  msc_on_clear_halt(uint8_t ep); /* host clears a halt: 0 = refuse (keep stalled), 1 = clear / 主机清除挂起：0 = 拒绝（保持 stall），1 = 清除 */

/* ---- called by the app ---- */
/* 由应用调用 */
void     msc_set_medium(int on);    /* 1: the card belongs to the computer; 0: "no medium" / 1：卡归电脑使用；0："no medium"（无介质） */
int      msc_poll(void);            /* main loop; returns 1 if it did something / 主循环调用；做了事情则返回 1 */
int      msc_ejected(void);         /* computer ejected the drive since msc_set_medium(1) / 自 msc_set_medium(1) 以来电脑已弹出该驱动器 */
uint32_t msc_kib_read(void);        /* statistics since msc_set_medium(1) / 自 msc_set_medium(1) 以来的统计 */
uint32_t msc_kib_written(void);
uint32_t msc_commands(void);        /* commands handled (changes = activity) / 已处理的命令数（有变化 = 有活动） */

#endif
