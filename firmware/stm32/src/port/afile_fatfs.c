/* afile_fatfs.c -- afile API on top of FatFs (target build). */
/* afile_fatfs.c -- 基于 FatFs 的 afile API（目标板构建）。 */
/*
 * Thin adapter from afile.h to FatFs (ChaN), so the audio code (wav.c,
 * mp3_reader.c, recorder.c) never includes ff.h and also builds on a PC,
 * where tests/host/afile_stdio.c implements the same API with stdio.
 * 从 afile.h 到 FatFs（ChaN）的薄适配层，使音频代码（wav.c、mp3_reader.c、
 * recorder.c）无需包含 ff.h，也能在 PC 上构建；在 PC 上由
 * tests/host/afile_stdio.c 用 stdio 实现同一套 API。
 *
 * Context: main loop only. FatFs here is not built reentrant, and the SD card
 * is driven over SPI by polling, so every call blocks the main loop for the
 * duration of the card access. Keep reads and writes in moderate pieces
 * (1-4 KB), as the readers and the recorder do, so engine_process() gets to
 * run often enough to keep the output FIFO filled.
 * 上下文：仅限主循环。这里的 FatFs 未按可重入方式构建，SD 卡通过 SPI 轮询驱动，
 * 因此每次调用都会在访问卡期间阻塞主循环。读写应分成适中的块（1-4 KB），
 * 正如各读取器和录音器所做的那样，以便 engine_process() 能足够频繁地运行，
 * 保持输出 FIFO 充满。
 *
 * Errors: every FatFs result other than FR_OK becomes -1; the exact FRESULT
 * is lost. Each afile_t embeds a FIL, which (with FF_FS_TINY = 0) carries its
 * own 512-byte sector buffer.
 * 错误：FR_OK 以外的所有 FatFs 结果都变为 -1，具体的 FRESULT 会丢失。
 * 每个 afile_t 内嵌一个 FIL，它（在 FF_FS_TINY = 0 时）自带 512 字节的扇区缓冲区。
 *
 * HINT: when debugging SD trouble, temporarily log the FRESULT value here;
 *       FR_DISK_ERR / FR_NOT_READY point at the card or the SPI driver,
 *       FR_NO_FILE / FR_NO_PATH at the path, FR_DENIED at a full card or
 *       read-only file.
 * 提示：调试 SD 卡问题时，可临时在这里记录 FRESULT 值；
 *       FR_DISK_ERR / FR_NOT_READY 指向卡或 SPI 驱动，
 *       FR_NO_FILE / FR_NO_PATH 指向路径，FR_DENIED 指向卡已满或文件只读。
 * HINT: seeks follow the FAT cluster chain (FF_USE_FASTSEEK is 0 in ffconf.h).
 *       If MP3 seeks in big files on a fragmented card are ever too slow,
 *       enable it there and attach a cluster link map here after f_open
 *       (set fil.cltbl, then f_lseek(&fil, CREATE_LINKMAP); see the FatFs
 *       f_lseek documentation in docs/vendor/fatfs).
 * 提示：定位（seek）会沿 FAT 簇链进行（ffconf.h 中 FF_USE_FASTSEEK 为 0）。
 *       若在碎片化的卡上对大 MP3 文件定位太慢，可在那里启用它，并在此处
 *       f_open 之后附加簇链接映射表（设置 fil.cltbl，然后调用
 *       f_lseek(&fil, CREATE_LINKMAP)；参见 docs/vendor/fatfs 中 FatFs 的
 *       f_lseek 文档）。
 */
#include "afile.h"

/* AFILE_WRITE creates the file or truncates an existing one. */
/* AFILE_WRITE 会创建文件，或截断已存在的文件。 */
int afile_open(afile_t *f, const char *path, int mode)
{
    BYTE m = mode == AFILE_WRITE ? (FA_WRITE | FA_CREATE_ALWAYS) : FA_READ;
    f->open = f_open(&f->fil, path, m) == FR_OK;
    return f->open ? 0 : -1;
}

/* Bytes read (fewer than n at end of file, 0 at the end), or -1 on error. */
/* 返回读取的字节数（接近文件末尾时少于 n，到达末尾时为 0），出错返回 -1。 */
int32_t afile_read(afile_t *f, void *buf, uint32_t n)
{
    UINT br = 0;
    return f_read(&f->fil, buf, n, &br) == FR_OK ? (int32_t)br : -1;
}

/* Bytes written (fewer than n when the card is full), or -1 on error. */
/* 返回写入的字节数（卡满时少于 n），出错返回 -1。 */
int32_t afile_write(afile_t *f, const void *buf, uint32_t n)
{
    UINT bw = 0;
    return f_write(&f->fil, buf, n, &bw) == FR_OK ? (int32_t)bw : -1;
}

/* Note FatFs semantics: in read mode a seek past the end stops at the end of
 * the file; in write mode it extends the file. afile_sync flushes cached data
 * and the directory entry (size) to the card without closing.
 * 注意 FatFs 的语义：读模式下定位超过末尾会停在文件末尾；写模式下则会扩展文件。
 * afile_sync 在不关闭文件的情况下，把缓存数据和目录项（大小）刷写到卡上。 */
int      afile_seek(afile_t *f, uint32_t pos) { return f_lseek(&f->fil, pos) == FR_OK ? 0 : -1; }
uint32_t afile_tell(afile_t *f)               { return (uint32_t)f_tell(&f->fil); }
uint32_t afile_size(afile_t *f)               { return (uint32_t)f_size(&f->fil); }
int      afile_sync(afile_t *f)               { return f_sync(&f->fil) == FR_OK ? 0 : -1; }

/* Safe on a file that failed to open or is already closed (f->open guard).
 * The afile_t must have been zeroed or opened before, though.
 * 对打开失败或已关闭的文件调用也是安全的（有 f->open 保护）。
 * 不过 afile_t 之前必须已清零或已打开过。 */
void afile_close(afile_t *f)
{
    if (f->open) f_close(&f->fil);
    f->open = 0;
}
