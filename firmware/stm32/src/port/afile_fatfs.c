/* afile_fatfs.c -- afile API on top of FatFs (target build). */
/*
 * Thin adapter from afile.h to FatFs (ChaN), so the audio code (wav.c,
 * mp3_reader.c, recorder.c) never includes ff.h and also builds on a PC,
 * where tests/host/afile_stdio.c implements the same API with stdio.
 *
 * Context: main loop only. FatFs here is not built reentrant, and the SD card
 * is driven over SPI by polling, so every call blocks the main loop for the
 * duration of the card access. Keep reads and writes in moderate pieces
 * (1-4 KB), as the readers and the recorder do, so engine_process() gets to
 * run often enough to keep the output FIFO filled.
 *
 * Errors: every FatFs result other than FR_OK becomes -1; the exact FRESULT
 * is lost. Each afile_t embeds a FIL, which (with FF_FS_TINY = 0) carries its
 * own 512-byte sector buffer.
 *
 * HINT: when debugging SD trouble, temporarily log the FRESULT value here;
 *       FR_DISK_ERR / FR_NOT_READY point at the card or the SPI driver,
 *       FR_NO_FILE / FR_NO_PATH at the path, FR_DENIED at a full card or
 *       read-only file.
 * HINT: seeks follow the FAT cluster chain (FF_USE_FASTSEEK is 0 in ffconf.h).
 *       If MP3 seeks in big files on a fragmented card are ever too slow,
 *       enable it there and attach a cluster link map here after f_open
 *       (set fil.cltbl, then f_lseek(&fil, CREATE_LINKMAP); see the FatFs
 *       f_lseek documentation in docs/vendor/fatfs).
 */
#include "afile.h"

/* AFILE_WRITE creates the file or truncates an existing one. */
int afile_open(afile_t *f, const char *path, int mode)
{
    BYTE m = mode == AFILE_WRITE ? (FA_WRITE | FA_CREATE_ALWAYS) : FA_READ;
    f->open = f_open(&f->fil, path, m) == FR_OK;
    return f->open ? 0 : -1;
}

/* Bytes read (fewer than n at end of file, 0 at the end), or -1 on error. */
int32_t afile_read(afile_t *f, void *buf, uint32_t n)
{
    UINT br = 0;
    return f_read(&f->fil, buf, n, &br) == FR_OK ? (int32_t)br : -1;
}

/* Bytes written (fewer than n when the card is full), or -1 on error. */
int32_t afile_write(afile_t *f, const void *buf, uint32_t n)
{
    UINT bw = 0;
    return f_write(&f->fil, buf, n, &bw) == FR_OK ? (int32_t)bw : -1;
}

/* Note FatFs semantics: in read mode a seek past the end stops at the end of
 * the file; in write mode it extends the file. afile_sync flushes cached data
 * and the directory entry (size) to the card without closing. */
int      afile_seek(afile_t *f, uint32_t pos) { return f_lseek(&f->fil, pos) == FR_OK ? 0 : -1; }
uint32_t afile_tell(afile_t *f)               { return (uint32_t)f_tell(&f->fil); }
uint32_t afile_size(afile_t *f)               { return (uint32_t)f_size(&f->fil); }
int      afile_sync(afile_t *f)               { return f_sync(&f->fil) == FR_OK ? 0 : -1; }

/* Safe on a file that failed to open or is already closed (f->open guard).
 * The afile_t must have been zeroed or opened before, though. */
void afile_close(afile_t *f)
{
    if (f->open) f_close(&f->fil);
    f->open = 0;
}
