/* oled.c -- see oled.h. Command set: SSD1306 datasheet section 10, SH1106 datasheet. */
/* oled.c -- 参见 oled.h。命令集：SSD1306 数据手册第 10 节，SH1106 数据手册。 */
/*
 * 128x64 monochrome OLED on I2C1 (address 0x3C, shared with the WM8960).
 * Works with SSD1306 (0.96") and SH1106 (1.3", 132-column RAM -> offset 2,
 * select with OLED_SH1106 in oled.h).
 * 接在 I2C1 上的 128x64 单色 OLED（地址 0x3C，与 WM8960 共用总线）。
 * 适用于 SSD1306（0.96"）和 SH1106（1.3"，RAM 为 132 列 -> 偏移 2，
 * 通过 oled.h 中的 OLED_SH1106 选择）。
 *
 * Design: all drawing goes into a RAM framebuffer s_fb (1 KiB) and only
 * marks "dirty" pages. The panel is updated by oled_flush_step(), which
 * sends ONE 8-pixel-high page per call (~3 ms of blocking I2C at 400 kHz),
 * so the main loop never stalls for the ~25 ms a full-screen update takes.
 * 设计：所有绘制都写入 RAM 帧缓冲区 s_fb（1 KiB），只把相应页标记为“脏”。
 * 屏幕由 oled_flush_step() 更新，每次调用只发送一（ONE）个 8 像素高的页
 * （400 kHz 下约 3 ms 的阻塞 I2C），因此主循环永远不会因整屏更新所需的
 * 约 25 ms 而卡住。
 *
 * Framebuffer layout = the controller's GDDRAM layout: s_fb[page][x], one
 * byte = 8 vertical pixels, bit 0 = top row of the page (y = page*8 + bit).
 * 帧缓冲区布局 = 控制器的 GDDRAM 布局：s_fb[page][x]，一个字节 = 垂直方向
 * 8 个像素，bit 0 = 该页的最上面一行（y = page*8 + bit）。
 *
 * Every I2C write starts with a control byte: 0x00 = the following bytes
 * are commands, 0x40 = the following bytes are display data.
 * 每次 I2C 写入都以一个控制字节开头：0x00 = 后续字节是命令，
 * 0x40 = 后续字节是显示数据。
 *
 * HINT: blank screen -> run the console "i2c" scan: 0x3C must answer
 * (some modules are strapped to 0x3D). Picture shifted by 2 columns or
 * garbage at the right edge -> OLED_SH1106 has the wrong value.
 * Upside down -> change 0xA1/0xC8 to 0xA0/0xC0 in init_seq.
 * 提示：屏幕全黑 -> 在控制台运行 "i2c" 扫描：0x3C 必须应答
 * （有些模块被跳线设为 0x3D）。画面偏移 2 列或右边缘出现乱码
 * -> OLED_SH1106 的值设错了。
 * 画面上下颠倒 -> 把 init_seq 中的 0xA1/0xC8 改为 0xA0/0xC0。
 */
#include "oled.h"
#include "board.h"
#include "i2c.h"
#include "font5x7.h"
#include <string.h>

static uint8_t s_fb[OLED_H / 8][OLED_W];
static uint8_t s_dirty;                       /* bit per page / 每页一位 */

/* Send n command bytes in one I2C transaction. 0 = ok (I2C error code otherwise). */
/* 在一次 I2C 传输中发送 n 个命令字节。0 = 成功（否则为 I2C 错误码）。 */
static int cmd(const uint8_t *c, uint32_t n)
{
    uint8_t ctrl = 0x00;                      /* Co=0, D/C=0: command stream / Co=0，D/C=0：命令流 */
    return i2c_write(I2C_ADDR_SSD1306, &ctrl, 1, c, n);
}

/* Configure the controller, clear the panel and switch it on.
 * Blocking ~30 ms (init + 8 page writes). -1 if the display does not ACK.
 * 配置控制器、清屏并打开显示。
 * 阻塞约 30 ms（初始化 + 8 次页写入）。显示屏无 ACK 时返回 -1。 */
int oled_init(void)
{
    static const uint8_t init_seq[] = {
        0xAE,             /* display off / 关闭显示 */
        0xD5, 0x80,       /* clock divide / 时钟分频 */
        0xA8, 0x3F,       /* multiplex 64 / 复用率 64 */
        0xD3, 0x00,       /* display offset / 显示偏移 */
        0x40,             /* start line 0 / 起始行 0 */
        0x8D, 0x14,       /* charge pump on (SSD1306; ignored by SH1106) / 打开电荷泵（SSD1306；SH1106 忽略） */
        0x20, 0x02,       /* page addressing mode / 页寻址模式 */
        0xA1, 0xC8,       /* segment remap + COM scan direction: normal orientation / 段重映射 + COM 扫描方向：正常方向 */
        0xDA, 0x12,       /* COM pins / COM 引脚 */
        0x81, 0x8F,       /* contrast / 对比度 */
        0xD9, 0xF1,       /* pre-charge / 预充电 */
        0xDB, 0x40,       /* VCOMH */
        0xA4, 0xA6,       /* resume RAM, non-inverted / 按 RAM 内容显示，不反色 */
        0xAF,             /* display on / 打开显示 */
    };
    /* Notes on the bytes above:
     *  D5 80: osc. frequency nibble 8, divide ratio 1 (datasheet default).
     *  8D 14: SSD1306 internal charge pump on -- the panel stays dark without it
     *         on modules without an external VCC supply.
     *  20 02: SSD1306 page addressing (SH1106 only has page mode; on it the
     *         pair is not a valid command pair, but the column it may set is
     *         overwritten by every flush anyway).
     *  DA 12: alternative COM pin configuration, needed by 128x64 panels.
     *  D9 F1: pre-charge phase 2 = 15, phase 1 = 1 clocks (internal pump).
     * 关于上面各字节的说明：
     *  D5 80：振荡器频率半字节为 8，分频比为 1（数据手册默认值）。
     *  8D 14：打开 SSD1306 内部电荷泵 -- 在没有外部 VCC 供电的模块上，
     *         不打开它屏幕会一直不亮。
     *  20 02：SSD1306 页寻址（SH1106 只有页模式；对它来说这一对不是有效的
     *         命令对，但它可能设置的列反正每次刷新都会被覆盖）。
     *  DA 12：备用 COM 引脚配置，128x64 屏需要。
     *  D9 F1：预充电阶段 2 = 15 个时钟，阶段 1 = 1 个时钟（内部电荷泵）。 */
    if (cmd(init_seq, sizeof init_seq)) return -1;
    oled_clear();
    oled_request_flush();
    while (oled_flush_step()) { }
    return 0;
}

void oled_clear(void) { memset(s_fb, 0, sizeof s_fb); s_dirty = 0xFF; }
void oled_request_flush(void) { s_dirty = 0xFF; }     /* resend all 8 pages / 重新发送全部 8 页 */

/* Set/clear one pixel; silently clipped outside 0..127 x 0..63. */
/* 设置/清除一个像素；超出 0..127 x 0..63 的部分被静默裁剪。 */
void oled_pixel(int x, int y, int on)
{
    if ((unsigned)x >= OLED_W || (unsigned)y >= OLED_H) return;   /* also catches x/y < 0 / 同时也能捕获 x/y < 0 */
    uint8_t m = (uint8_t)(1u << (y & 7));
    if (on) s_fb[y >> 3][x] |= m; else s_fb[y >> 3][x] &= (uint8_t)~m;
    s_dirty |= (uint8_t)(1u << (y >> 3));
}

void oled_hline(int x, int y, int w, int on) { for (int i = 0; i < w; i++) oled_pixel(x + i, y, on); }
void oled_vline(int x, int y, int h, int on) { for (int i = 0; i < h; i++) oled_pixel(x, y + i, on); }

/* Outline (fill = 0) or solid (fill = 1) rectangle. */
/* 空心（fill = 0）或实心（fill = 1）矩形。 */
void oled_rect(int x, int y, int w, int h, int fill, int on)
{
    if (fill) { for (int j = 0; j < h; j++) oled_hline(x, y + j, w, on); return; }
    oled_hline(x, y, w, on); oled_hline(x, y + h - 1, w, on);
    oled_vline(x, y, h, on); oled_vline(x + w - 1, y, h, on);
}

/* XOR a rectangle: used to highlight the selected menu line. */
/* 对一个矩形区域做异或：用于高亮选中的菜单行。 */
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
 * edge; returns the x after the last character.
 * 用 5x7 字体绘制 ASCII 文本，左上角位于 (x, y)，放大 `scale` 倍。
 * 字符间距为 6*scale 像素（5 像素字形 + 1 像素间隙）。只置位像素（背景透明）：
 * 请先清除该区域。到达右边缘时停止；返回最后一个字符之后的 x。 */
int oled_text(int x, int y, const char *s, int scale)
{
    if (scale < 1) scale = 1;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7E) c = '?';            /* non-ASCII (e.g. UTF-8 names) / 非 ASCII（例如 UTF-8 文件名） */
        const uint8_t *g = k_font5x7[c - 0x20];       /* 5 column bytes, bit 0 = top row / 5 个列字节，bit 0 = 最上一行 */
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
/* 以像素计的宽度，不含末尾 1 像素的间隙。 */
int  oled_text_width(const char *s, int scale) { return (int)strlen(s) * 6 * scale - scale; }
void oled_text_center(int y, const char *s, int scale) { oled_text((OLED_W - oled_text_width(s, scale)) / 2, y, s, scale); }

/* Framed bar filled num/den (clamped to 100 %). 64-bit math avoids overflow
 * for large byte/ms counts.
 * 带边框的进度条，按 num/den 填充（上限为 100 %）。使用 64 位运算，避免
 * 字节数/毫秒数较大时溢出。 */
void oled_progress(int x, int y, int w, int h, uint32_t num, uint32_t den)
{
    oled_rect(x, y, w, h, 0, 1);
    int fill = den ? (int)((uint64_t)(w - 2) * (num > den ? den : num) / den) : 0;
    oled_rect(x + 1, y + 1, fill, h - 2, 1, 1);
}

/* Send the lowest-numbered dirty page to the panel. Returns 1 while more
 * pages are dirty, so the main loop calls it once per pass. Blocking ~3 ms.
 * I2C errors are ignored here (the page is still marked clean); a
 * oled_request_flush() later repaints everything.
 * 把编号最小的脏页发送到屏幕。仍有其他脏页时返回 1，因此主循环每轮调用它
 * 一次。阻塞约 3 ms。这里忽略 I2C 错误（该页仍被标记为干净）；之后调用
 * oled_request_flush() 会重绘全部内容。 */
int oled_flush_step(void)
{
    if (!s_dirty) return 0;
    int page = 0;
    while (!(s_dirty & (1u << page))) page++;
    uint8_t col = OLED_SH1106 ? 2u : 0u;
    /* B0|page = page address, 0x00|low nibble + 0x10|high nibble = start column */
    /* B0|page = 页地址，0x00|低半字节 + 0x10|高半字节 = 起始列 */
    uint8_t addr[3] = { (uint8_t)(0xB0u | page), (uint8_t)(0x00u | (col & 0x0Fu)), (uint8_t)(0x10u | (col >> 4)) };
    cmd(addr, 3);
    uint8_t ctrl = 0x40;                              /* data stream / 数据流 */
    i2c_write(I2C_ADDR_SSD1306, &ctrl, 1, s_fb[page], OLED_W);
    s_dirty &= (uint8_t)~(1u << page);
    return s_dirty != 0;
}

void oled_set_contrast(uint8_t c) { uint8_t b[2] = { 0x81, c }; cmd(b, 2); }   /* 0..255 */
void oled_power(int on)           { uint8_t b = on ? 0xAF : 0xAE; cmd(&b, 1); }   /* RAM kept / RAM 内容保留 */
