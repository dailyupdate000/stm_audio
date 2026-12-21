/* oled.c -- see oled.h. Command set: SSD1306 datasheet section 10, SH1106 datasheet. */
/*
 * 128x64 monochrome OLED on I2C1 (address 0x3C, shared with the WM8960).
 * Works with SSD1306 (0.96") and SH1106 (1.3", 132-column RAM -> offset 2,
 * select with OLED_SH1106 in oled.h).
 *
 * Design: all drawing goes into a RAM framebuffer s_fb (1 KiB) and only
 * marks "dirty" pages. The panel is updated by oled_flush_step(), which
 * sends ONE 8-pixel-high page per call (~3 ms of blocking I2C at 400 kHz),
 * so the main loop never stalls for the ~25 ms a full-screen update takes.
 *
 * Framebuffer layout = the controller's GDDRAM layout: s_fb[page][x], one
 * byte = 8 vertical pixels, bit 0 = top row of the page (y = page*8 + bit).
 *
 * Every I2C write starts with a control byte: 0x00 = the following bytes
 * are commands, 0x40 = the following bytes are display data.
 *
 * HINT: blank screen -> run the console "i2c" scan: 0x3C must answer
 * (some modules are strapped to 0x3D). Picture shifted by 2 columns or
 * garbage at the right edge -> OLED_SH1106 has the wrong value.
 * Upside down -> change 0xA1/0xC8 to 0xA0/0xC0 in init_seq.
 */
#include "oled.h"
#include "board.h"
#include "i2c.h"
#include "font5x7.h"
#include <string.h>

static uint8_t s_fb[OLED_H / 8][OLED_W];
static uint8_t s_dirty;                       /* bit per page */

/* Send n command bytes in one I2C transaction. 0 = ok (I2C error code otherwise). */
static int cmd(const uint8_t *c, uint32_t n)
{
    uint8_t ctrl = 0x00;                      /* Co=0, D/C=0: command stream */
    return i2c_write(I2C_ADDR_SSD1306, &ctrl, 1, c, n);
}

/* Configure the controller, clear the panel and switch it on.
 * Blocking ~30 ms (init + 8 page writes). -1 if the display does not ACK. */
int oled_init(void)
{
    static const uint8_t init_seq[] = {
        0xAE,             /* display off */
        0xD5, 0x80,       /* clock divide */
        0xA8, 0x3F,       /* multiplex 64 */
        0xD3, 0x00,       /* display offset */
        0x40,             /* start line 0 */
        0x8D, 0x14,       /* charge pump on (SSD1306; ignored by SH1106) */
        0x20, 0x02,       /* page addressing mode */
        0xA1, 0xC8,       /* segment remap + COM scan direction: normal orientation */
        0xDA, 0x12,       /* COM pins */
        0x81, 0x8F,       /* contrast */
        0xD9, 0xF1,       /* pre-charge */
        0xDB, 0x40,       /* VCOMH */
        0xA4, 0xA6,       /* resume RAM, non-inverted */
        0xAF,             /* display on */
    };
    /* Notes on the bytes above:
     *  D5 80: osc. frequency nibble 8, divide ratio 1 (datasheet default).
     *  8D 14: SSD1306 internal charge pump on -- the panel stays dark without it
     *         on modules without an external VCC supply.
     *  20 02: SSD1306 page addressing (SH1106 only has page mode; on it the
     *         pair is not a valid command pair, but the column it may set is
     *         overwritten by every flush anyway).
     *  DA 12: alternative COM pin configuration, needed by 128x64 panels.
     *  D9 F1: pre-charge phase 2 = 15, phase 1 = 1 clocks (internal pump). */
    if (cmd(init_seq, sizeof init_seq)) return -1;
    oled_clear();
    oled_request_flush();
    while (oled_flush_step()) { }
    return 0;
}

void oled_clear(void) { memset(s_fb, 0, sizeof s_fb); s_dirty = 0xFF; }
void oled_request_flush(void) { s_dirty = 0xFF; }     /* resend all 8 pages */

/* Set/clear one pixel; silently clipped outside 0..127 x 0..63. */
void oled_pixel(int x, int y, int on)
{
    if ((unsigned)x >= OLED_W || (unsigned)y >= OLED_H) return;   /* also catches x/y < 0 */
    uint8_t m = (uint8_t)(1u << (y & 7));
    if (on) s_fb[y >> 3][x] |= m; else s_fb[y >> 3][x] &= (uint8_t)~m;
    s_dirty |= (uint8_t)(1u << (y >> 3));
}

void oled_hline(int x, int y, int w, int on) { for (int i = 0; i < w; i++) oled_pixel(x + i, y, on); }
void oled_vline(int x, int y, int h, int on) { for (int i = 0; i < h; i++) oled_pixel(x, y + i, on); }

/* Outline (fill = 0) or solid (fill = 1) rectangle. */
void oled_rect(int x, int y, int w, int h, int fill, int on)
{
    if (fill) { for (int j = 0; j < h; j++) oled_hline(x, y + j, w, on); return; }
    oled_hline(x, y, w, on); oled_hline(x, y + h - 1, w, on);
    oled_vline(x, y, h, on); oled_vline(x + w - 1, y, h, on);
}

/* XOR a rectangle: used to highlight the selected menu line. */
void oled_invert_rect(int x, int y, int w, int h)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            if ((unsigned)i >= OLED_W || (unsigned)j >= OLED_H) continue;
            s_fb[j >> 3][i] ^= (uint8_t)(1u << (j & 7));
            s_dirty |= (uint8_t)(1u << (j >> 3));
        }
}

/* Draw ASCII text with the 5x7 font, top-left at (x, y), enlarged `scale`
 * times. Characters are 6*scale px apart (5 px glyph + 1 px gap). Only sets
 * pixels (transparent background): clear the area first. Stops at the right
 * edge; returns the x after the last character. */
int oled_text(int x, int y, const char *s, int scale)
{
    if (scale < 1) scale = 1;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7E) c = '?';            /* non-ASCII (e.g. UTF-8 names) */
        const uint8_t *g = k_font5x7[c - 0x20];       /* 5 column bytes, bit 0 = top row */
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (g[col] & (1u << row))
                    for (int dx = 0; dx < scale; dx++)
                        for (int dy = 0; dy < scale; dy++)
                            oled_pixel(x + col * scale + dx, y + row * scale + dy, 1);
        x += 6 * scale;
        if (x >= OLED_W) break;
    }
    return x;
}

/* Width in pixels without the trailing 1-px gap. */
int  oled_text_width(const char *s, int scale) { return (int)strlen(s) * 6 * scale - scale; }
void oled_text_center(int y, const char *s, int scale) { oled_text((OLED_W - oled_text_width(s, scale)) / 2, y, s, scale); }

/* Framed bar filled num/den (clamped to 100 %). 64-bit math avoids overflow
 * for large byte/ms counts. */
void oled_progress(int x, int y, int w, int h, uint32_t num, uint32_t den)
{
    oled_rect(x, y, w, h, 0, 1);
    int fill = den ? (int)((uint64_t)(w - 2) * (num > den ? den : num) / den) : 0;
    oled_rect(x + 1, y + 1, fill, h - 2, 1, 1);
}

/* Send the lowest-numbered dirty page to the panel. Returns 1 while more
 * pages are dirty, so the main loop calls it once per pass. Blocking ~3 ms.
 * I2C errors are ignored here (the page is still marked clean); a
 * oled_request_flush() later repaints everything. */
int oled_flush_step(void)
{
    if (!s_dirty) return 0;
    int page = 0;
    while (!(s_dirty & (1u << page))) page++;
    uint8_t col = OLED_SH1106 ? 2u : 0u;
    /* B0|page = page address, 0x00|low nibble + 0x10|high nibble = start column */
    uint8_t addr[3] = { (uint8_t)(0xB0u | page), (uint8_t)(0x00u | (col & 0x0Fu)), (uint8_t)(0x10u | (col >> 4)) };
    cmd(addr, 3);
    uint8_t ctrl = 0x40;                              /* data stream */
    i2c_write(I2C_ADDR_SSD1306, &ctrl, 1, s_fb[page], OLED_W);
    s_dirty &= (uint8_t)~(1u << page);
    return s_dirty != 0;
}

void oled_set_contrast(uint8_t c) { uint8_t b[2] = { 0x81, c }; cmd(b, 2); }   /* 0..255 */
void oled_power(int on)           { uint8_t b = on ? 0xAF : 0xAE; cmd(&b, 1); }   /* RAM kept */
