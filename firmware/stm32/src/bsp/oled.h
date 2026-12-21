/*
 * oled.h -- 128x64 monochrome OLED over I2C (SSD1306 0.96" or SH1106 1.3").
 * Set OLED_SH1106=1 for 1.3" modules (most are SH1106: 132 columns, offset 2).
 *
 * Drawing goes to a RAM frame buffer; oled_flush_step() sends ONE page
 * (128 bytes, ~3 ms at 400 kHz) per call, so screen updates never stall
 * the audio pipeline. Call it from the main loop until it returns 0.
 */
#ifndef OLED_DRV_H
#define OLED_DRV_H

#include <stdint.h>

#ifndef OLED_SH1106
#define OLED_SH1106 1
#endif

#define OLED_W 128
#define OLED_H 64

int  oled_init(void);                       /* 0 ok */
void oled_clear(void);
void oled_pixel(int x, int y, int on);
void oled_hline(int x, int y, int w, int on);
void oled_vline(int x, int y, int h, int on);
void oled_rect(int x, int y, int w, int h, int fill, int on);
void oled_invert_rect(int x, int y, int w, int h);
/* 5x7 font, 6 px advance; scale 1 or 2. Returns x after the text. */
int  oled_text(int x, int y, const char *s, int scale);
int  oled_text_width(const char *s, int scale);
void oled_text_center(int y, const char *s, int scale);
void oled_progress(int x, int y, int w, int h, uint32_t num, uint32_t den);
void oled_request_flush(void);              /* mark the whole screen dirty */
int  oled_flush_step(void);                 /* 1 = more pages pending */
void oled_set_contrast(uint8_t c);
void oled_power(int on);

#endif
