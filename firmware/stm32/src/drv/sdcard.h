/*
 * sdcard.h -- microSD in SPI mode on SPI1 (SD Physical Layer Simplified Spec v9, ch. 7).
 * SDSC, SDHC and SDXC cards. 400 kHz during init, 21 MHz afterwards.
 * Blocking, main-loop only. Used by FatFs through drv/diskio.c.
 */
#ifndef SDCARD_H
#define SDCARD_H

#include <stdint.h>

int      sd_init(void);                      /* 0 ok, <0 error code (see sdcard.c) */
int      sd_present(void);                   /* card-detect switch (pin set up in board_init) */
int      sd_read(uint8_t *buf, uint32_t sector, uint32_t count);
int      sd_write(const uint8_t *buf, uint32_t sector, uint32_t count);
int      sd_sync(void);
uint32_t sd_sector_count(void);              /* from CSD (valid after sd_init() == 0) */
int      sd_is_ready(void);                  /* 0 after removal or a failed read/write */

#endif
