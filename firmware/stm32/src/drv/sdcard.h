/*
 * sdcard.h -- microSD in SPI mode on SPI1 (SD Physical Layer Simplified Spec v9, ch. 7).
 * SDSC, SDHC and SDXC cards. 400 kHz during init, 21 MHz afterwards.
 * Blocking, main-loop only. Used by FatFs through drv/diskio.c.
 * sdcard.h —— SPI1 上以 SPI 模式工作的 microSD 卡（SD Physical Layer Simplified
 * Spec v9，第 7 章）。支持 SDSC、SDHC 和 SDXC 卡。初始化期间 400 kHz，之后 21 MHz。
 * 阻塞式，只能在主循环中使用。FatFs 通过 drv/diskio.c 使用它。
 */
#ifndef SDCARD_H
#define SDCARD_H

#include <stdint.h>

int      sd_init(void);                      /* 0 ok, <0 error code (see sdcard.c) / 0 表示成功，<0 为错误码（见 sdcard.c） */
int      sd_present(void);                   /* card-detect switch (pin set up in board_init) / 卡检测开关（引脚在 board_init 中配置） */
int      sd_read(uint8_t *buf, uint32_t sector, uint32_t count);
int      sd_write(const uint8_t *buf, uint32_t sector, uint32_t count);
int      sd_sync(void);
uint32_t sd_sector_count(void);              /* from CSD (valid after sd_init() == 0) / 来自 CSD（sd_init() == 0 之后有效） */
int      sd_is_ready(void);                  /* 0 after removal or a failed read/write / 拔卡或读写失败后为 0 */

#endif
