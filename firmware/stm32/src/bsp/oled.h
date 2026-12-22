/*
 * oled.h -- 128x64 monochrome OLED over I2C (SSD1306 0.96" or SH1106 1.3").
 * Set OLED_SH1106=1 for 1.3" modules (most are SH1106: 132 columns, offset 2).
 * oled.h —— 通过 I2C 连接的 128x64 单色 OLED（SSD1306 0.96" 或 SH1106 1.3"）。
 * 1.3" 模块请设置 OLED_SH1106=1（大多数是 SH1106：132 列，偏移 2）。
 *
 * Drawing goes to a RAM frame buffer; oled_flush_step() sends ONE page
 * (128 bytes, ~3 ms at 400 kHz) per call, so screen updates never stall
 * the audio pipeline. Call it from the main loop until it returns 0.
 * 绘图写入 RAM 帧缓冲区；oled_flush_step() 每次调用只发送一页（128 字节，
 * 400 kHz 下约 3 ms），因此屏幕刷新永远不会卡住音频流水线。在主循环中反复
 * 调用它，直到返回 0。
 */
#ifndef OLED_DRV_H
#define OLED_DRV_H

#include <stdint.h>

#ifndef OLED_SH1106
#define OLED_SH1106 1
#endif

#define OLED_W 128
#define OLED_H 64

int  oled_init(void);                       /* 0 ok / 0 = 成功 */
void oled_clear(void);
void oled_pixel(int x, int y, int on);
void oled_hline(int x, int y, int w, int on);
void oled_vline(int x, int y, int h, int on);
void oled_rect(int x, int y, int w, int h, int fill, int on);
void oled_invert_rect(int x, int y, int w, int h);
/* 5x7 font, 6 px advance; scale 1 or 2. Returns x after the text.
 * 5x7 字体，字距 6 px；缩放 1 或 2。返回文本之后的 x 坐标。 */
int  oled_text(int x, int y, const char *s, int scale);
int  oled_text_width(const char *s, int scale);
void oled_text_center(int y, const char *s, int scale);
void oled_progress(int x, int y, int w, int h, uint32_t num, uint32_t den);
void oled_request_flush(void);              /* mark the whole screen dirty / 将整个屏幕标记为需刷新 */
int  oled_flush_step(void);                 /* 1 = more pages pending / 1 = 还有页待发送 */
void oled_set_contrast(uint8_t c);
void oled_power(int on);

#endif
