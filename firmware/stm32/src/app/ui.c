/* ui.c -- see ui.h. Screen layouts are shown in docs/user_manual.md and as
 * pictures in docs/images/screen_*.svg (tools/docs/gen_pictures.py draws
 * them with the same 5x7 font and the same coordinates as this file).
 * ui.c —— 参见 ui.h。界面布局见 docs/user_manual.md，图片见 docs/images/screen_*.svg
 * （tools/docs/gen_pictures.py 用与本文件相同的 5x7 字体和相同坐标绘制它们）。 */
/*
 * All OLED screens plus the navigation of the list screens.
 * 所有 OLED 界面，以及列表界面的导航。
 *
 * Rendering model: ui_render() is called every 100 ms by app_loop(). It
 * clears the RAM frame buffer (bsp/oled.c), redraws the whole current screen
 * from application state (g_app, g_set, engine, practice ...), and the
 * buffer is then sent to the display one 128-byte page per main-loop pass
 * by oled_flush_step(), so a frame never blocks the audio for long.
 * Drawing functions only READ state; they never change it.
 * 渲染模型：app_loop() 每 100 ms 调用一次 ui_render()。它清空 RAM 帧缓冲区（bsp/oled.c），
 * 根据应用状态（g_app、g_set、引擎、练习等）重绘整个当前界面，然后由 oled_flush_step()
 * 在每一轮主循环中把缓冲区按每次一个 128 字节页发送到显示屏，因此一帧永远不会长时间
 * 阻塞音频。绘制函数只读取状态，从不修改它。
 *
 * Coordinates: 128 x 64 pixels, origin top left. The 5x7 font is 6 px per
 * character at scale 1 (21 columns), 12 px at scale 2. Typical layout:
 * title or status bar at y 0..8 with a line at y 9, list rows from y 12,
 * 10 px apart (ROWS = 5), toast bar at y 52..63.
 * 坐标：128 x 64 像素，原点在左上角。5x7 字体在 1 倍缩放时每字符 6 px（21 列），
 * 2 倍时 12 px。典型布局：标题或状态栏在 y 0..8，y 9 处一条横线，列表行从 y 12 开始，
 * 间距 10 px（ROWS = 5），提示条（toast）在 y 52..63。
 *
 * Input: app.c routes buttons on list screens to ui_list_button() (keys
 * mapped to UP/DOWN/OK/BACK) and the knob to ui_list_encoder().
 * g_app.sel = selected row, g_app.top = first visible row.
 * 输入：app.c 把列表界面上的按键交给 ui_list_button()（按键映射为 UP/DOWN/OK/BACK），
 * 把旋钮交给 ui_list_encoder()。g_app.sel = 选中行，g_app.top = 第一个可见行。
 *
 * Context: main loop only. Some actions here do blocking SD reads (bookmark
 * list, folder listing); the Review list is read incrementally by
 * ui_process() instead, because stats.csv can be long.
 * 上下文：仅主循环。这里的某些操作会进行阻塞的 SD 读取（书签列表、文件夹列表）；
 * 复习列表则改由 ui_process() 增量读取，因为 stats.csv 可能很长。
 *
 * HINT: to add a screen: SCR_xxx in app.h, a draw_xxx() here, a case in
 *       ui_render(); for a list screen also list_count() and the OK
 *       handling in ui_list_button(); and a way in (e.g. a k_menu entry).
 * HINT: to add a menu item, add the text to k_menu[] AND the M_xxx enum at
 *       the same position, then a case in menu_ok().
 * HINT: check new text with the 21-column limit in mind: oled_text() does
 *       not wrap; use draw_wrapped() for free text.
 * 提示：添加一个界面：app.h 中加 SCR_xxx，这里加 draw_xxx()，ui_render() 中加一个 case；
 *       若是列表界面，还要改 list_count() 和 ui_list_button() 中的 OK 处理；
 *       以及一个进入途径（例如 k_menu 的一项）。
 * 提示：添加菜单项时，把文本加入 k_menu[]，并在相同位置加入 M_xxx 枚举，
 *       然后在 menu_ok() 中加一个 case。
 * 提示：检查新文本时注意 21 列的限制：oled_text() 不会自动换行；
 *       自由文本请用 draw_wrapped()。
 */
#include "ui.h"
#include "app.h"
#include "settings.h"
#include "files.h"
#include "practice.h"
#include "vibtimer.h"
#include "audio_engine.h"
#include "recorder.h"
#include "oled.h"
#include "rtc.h"
#include "bt_module.h"
#include "i2s_audio.h"
#include "i2c.h"
#include "board.h"
#include "systime.h"
#include "vibra.h"
#include "remote_protocol.h"
#include "ff.h"
#include "subtitle.h"
#include "review.h"
#include "intonation.h"
#include "usb_otg.h"
#include "usb_msc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROWS 5                                  /* list rows under the title / 标题下方的列表行数 */
#define COLS 21                                 /* characters per line: 128 px / 6 px / 每行字符数：128 px / 6 px */

/* Review list: in CCM (CPU only; the SD card driver does not use DMA, so the
 * FatFs file object may live there too).
 * 复习列表：放在 CCM 中（只有 CPU 可访问；SD 卡驱动不用 DMA，因此 FatFs 文件对象
 * 也可以放在那里）。 */
static AB_CCM review_t s_rv;
static int s_rv_autostart;                      /* start practice when loading finishes / 加载完成后开始练习 */

/* ------------------------------------------------------------- helpers */
/* 辅助函数 */
/* ms -> "m:ss", or "h:mm:ss" from one hour on (rounded down to seconds).
 * ms -> "m:ss"，满一小时起为 "h:mm:ss"（向下取整到秒）。 */
static void fmt_time(char *b, uint32_t cap, uint32_t ms)
{
    uint32_t s = ms / 1000u;
    if (s >= 3600u) snprintf(b, cap, "%lu:%02lu:%02lu", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u), (unsigned long)(s % 60u));
    else            snprintf(b, cap, "%lu:%02lu", (unsigned long)(s / 60u), (unsigned long)(s % 60u));
}

/* Screen title on the top line with a separator line under it (y = 9).
 * 界面标题位于最上一行，下方有一条分隔线（y = 9）。 */
static void title(const char *t)
{
    oled_text(0, 0, t, 1);
    oled_hline(0, 9, OLED_W, 1);
}

/* List row i (0..ROWS-1 on screen, not the list index). The selected row
 * is drawn inverted (white bar, black text).
 * 列表第 i 行（屏幕上的 0..ROWS-1，不是列表下标）。选中行反色绘制（白条黑字）。 */
static void row(int i, const char *text, int selected)
{
    int y = 12 + i * 10;
    oled_text(4, y + 1, text, 1);
    if (selected) oled_invert_rect(0, y, OLED_W, 10);
}

/* Clamp the selection to 0..count-1 (no wrap-around) and move the visible
 * window (top) so the selection stays on screen.
 * 把选中项钳制在 0..count-1（不回绕），并移动可见窗口（top），使选中项保持在屏幕上。 */
static void list_scroll(int count)
{
    if (g_app.sel < 0) g_app.sel = 0;
    if (g_app.sel >= count) g_app.sel = count ? count - 1 : 0;
    if (g_app.sel < g_app.top) g_app.top = g_app.sel;
    if (g_app.sel >= g_app.top + ROWS) g_app.top = g_app.sel - ROWS + 1;
}

/* Toast (app_toast) as an inverted bar at the bottom, over everything else;
 * drawn last in ui_render(). The signed difference handles millis() wrap.
 * 提示（app_toast）以反色条显示在底部，覆盖其他所有内容；在 ui_render() 中最后绘制。
 * 有符号差值可处理 millis() 回绕。 */
static void draw_toast(void)
{
    if ((int32_t)(millis() - g_app.toast_until) >= 0 || !g_app.toast[0]) return;
    oled_rect(0, 52, OLED_W, 12, 1, 0);
    oled_text_center(54, g_app.toast, 1);
    oled_invert_rect(0, 52, OLED_W, 12);
}

/* Player status bar: icons from the left (each oled_text returns the x
 * after the text, +4 px gap), battery % right-aligned.
 *   BT / BT:V  headset connected (music / voice)   bt..  connecting
 *   W          phone/watch connected over BLE       Tnn   timer minutes left
 *   AB         A-B loop active                      LOCK  buttons locked
 *   +nn%       charging
 * 播放器状态栏：图标从左往右排（每个 oled_text 返回文本之后的 x，再加 4 px 间隔），
 * 电量百分比右对齐。上表含义：BT / BT:V 耳机已连接（音乐 / 语音），bt.. 正在连接；
 * W 手机/手表经 BLE 已连接，Tnn 定时器剩余分钟数；AB A-B 循环生效，LOCK 按键已锁定；
 * +nn% 正在充电。 */
static void status_bar(void)
{
    char b[24];
    int x = 0;                                          /* next free x position / 下一个空闲的 x 位置 */
    if (g_app.bt_conn >= BT_CONNECTED) x = oled_text(x, 0, g_app.bt_mode == LINK_MODE_HFP ? "BT:V" : "BT", 1) + 4;
    else if (g_app.bt_conn == BT_SCANNING || g_app.bt_conn == BT_CONNECTING) x = oled_text(x, 0, "bt..", 1) + 4;
    if (g_app.ble_connected) x = oled_text(x, 0, "W", 1) + 4;
    if (vt_mode() != VT_OFF) { snprintf(b, sizeof b, "T%lu", (unsigned long)((vt_remaining_s() + 59u) / 60u)); x = oled_text(x, 0, b, 1) + 4; }
    if (g_app.ab_stage == 2) x = oled_text(x, 0, "AB", 1) + 4;
    if (g_app.locked) x = oled_text(x, 0, "LOCK", 1) + 4;
    if (g_app.charging) snprintf(b, sizeof b, "+%u%%", g_app.battery_pct);
    else snprintf(b, sizeof b, "%u%%", g_app.battery_pct);
    oled_text(OLED_W - oled_text_width(b, 1), 0, b, 1);
    oled_hline(0, 9, OLED_W, 1);
}

/* Word-wrap text into at most max_lines lines of COLS characters, starting
 * at y, 9 px apart. A word longer than a line is cut. If the text does not
 * fit, the last line ends in "~". Returns the number of lines drawn.
 * 把文本按词换行，最多 max_lines 行、每行 COLS 个字符，从 y 开始，行距 9 px。
 * 比一行还长的词会被截断。若文本放不下，最后一行以 "~" 结尾。返回绘制的行数。 */
static int draw_wrapped(const char *s, int y, int max_lines)
{
    char line[COLS + 1];
    int lines = 0;
    while (*s && lines < max_lines) {
        while (*s == ' ') s++;
        uint32_t n = 0, last_space = 0;
        while (s[n] && n < COLS) { if (s[n] == ' ') last_space = n; n++; }
        /* text continues past this line: break at the last space if any
         * 文本超出本行：若有空格则在最后一个空格处断行 */
        if (s[n] && last_space) n = last_space;         /* break at a space / 在空格处断行 */
        memcpy(line, s, n);
        line[n] = 0;
        s += n;
        while (*s == ' ') s++;
        /* last allowed line but text left: mark the cut with '~'
         * 已是允许的最后一行但仍有剩余文本：用 '~' 标记截断 */
        if (*s && lines == max_lines - 1) { if (n >= COLS) n = COLS - 1u; line[n] = '~'; line[n + 1u] = 0; }
        oled_text(0, y + lines * 9, line, 1);
        lines++;
    }
    return lines;
}

/* Gap mode countdown: "Repeat now" + a bar that empties.
 * 间隙模式倒计时："Repeat now" + 一个逐渐变空的进度条。 */
static void draw_gap(int y)
{
    if (!app_gap_active()) return;
    oled_rect(0, y - 1, OLED_W, 9, 1, 0);               /* clear what is under it / 清除其下方的内容 */
    int x = oled_text(0, y, "Repeat now", 1) + 4;
    oled_progress(x, y, OLED_W - x, 7, app_gap_remaining_ms(), app_gap_total_ms());
}

/* --------------------------------------------------------------- player */
/* 播放器 */
/* Player with subtitles: three lines of text instead of the big state icon
 *   [status bar                         ]
 *   Where is the station? It's
 *   next to the bank on the left
 *   side of the road.
 *   [========progress=========          ]
 *   1.00x  >  0:12/3:40          Vol 60
 *   Repeat now [######      ]   (gap mode)
 * 带字幕的播放器：用三行文本代替大的状态图标（见上图：状态栏、三行字幕、进度条、
 * 速度 / 播放状态 / 时间 / 音量，以及间隙模式下的 "Repeat now" 倒计时条）。 */
static void draw_player_subtitles(struct sub_s *subs)
{
    char b[32], t1[12], t2[12];
    const char *txt = sub_text_at(subs, engine_pos_ms());
    if (txt && *txt) draw_wrapped(txt, 12, 3);              /* y 12..38, 3 lines max / y 12..38，最多 3 行 */
    else {                                                  /* between lines: file name / 两句之间：显示文件名 */
        int i = files_index_of(engine_path());
        oled_text(0, 12, i >= 0 ? files_get((uint32_t)i)->show : files_basename(engine_path()), 1);
    }
    oled_progress(0, 40, OLED_W, 4, engine_pos_ms(), engine_duration_ms());
    snprintf(b, sizeof b, "%u.%02ux", g_set.speed_x100 / 100u, g_set.speed_x100 % 100u);
    int xe = oled_text(0, 47, b, 1);
    if (g_app.knob == KNOB_SPEED) oled_invert_rect(0, 46, xe, 9);
    fmt_time(t1, sizeof t1, engine_pos_ms());
    fmt_time(t2, sizeof t2, engine_duration_ms());
    snprintf(b, sizeof b, "%s %s/%s", engine_state() == ENG_PLAYING ? ">" : "||", t1, t2);
    oled_text(xe + 6, 47, b, 1);
    if (g_app.knob == KNOB_VOLUME) {
        snprintf(b, sizeof b, "V%u", g_set.volume);
        int xv = OLED_W - oled_text_width(b, 1);
        oled_text(xv, 47, b, 1);
        oled_invert_rect(xv - 1, 46, OLED_W - xv + 1, 9);
    }
    draw_gap(56);
}

/* Main player screen (no subtitles):
 *   status bar / file name / big play state + time / progress bar with
 *   A-B markers / speed, last score, volume (the one the knob changes is
 *   inverted) / hint line or gap countdown.
 * 主播放器界面（无字幕）：状态栏 / 文件名 / 大的播放状态 + 时间 / 带 A-B 标记的进度条 /
 * 速度、上次得分、音量（旋钮当前调节的那一项反色显示）/ 提示行或间隙倒计时。 */
static void draw_player(void)
{
    char b[32], t1[12], t2[12];
    status_bar();
    const char *path = engine_path();
    if (!path[0]) {
        oled_text_center(18, g_app.sd_ok ? "No file open" : "Insert microSD", 1);
        oled_text_center(30, "MENU > Files", 1);
        oled_text_center(42, "or press PLAY", 1);
        return;
    }
    struct sub_s *subs = app_subtitles();
    if (subs) { draw_player_subtitles(subs); return; }
    int i = files_index_of(path);
    const char *name = i >= 0 ? files_get((uint32_t)i)->show : files_basename(path);
    oled_text(0, 12, name, 1);

    const char *st = engine_state() == ENG_PLAYING ? ">" : engine_state() == ENG_PAUSED ? "||" : "[]";
    oled_text(0, 22, st, 2);
    fmt_time(t1, sizeof t1, engine_pos_ms());
    fmt_time(t2, sizeof t2, engine_duration_ms());
    snprintf(b, sizeof b, "%s/%s", t1, t2);
    oled_text(26, 26, b, 1);

    uint32_t dur = engine_duration_ms();
    oled_progress(0, 38, OLED_W, 5, engine_pos_ms(), dur);
    uint32_t a, bb;
    /* A-B markers: x = pos * 127 / duration; 64-bit math because
     * ms * 127 overflows 32 bits for files longer than ~9 hours
     * A-B 标记：x = pos * 127 / duration；使用 64 位运算，因为对于长于约 9 小时的文件，
     * ms * 127 会超出 32 位 */
    if (engine_loop(&a, &bb) && dur) {                      /* A-B markers / A-B 标记 */
        oled_vline((int)((uint64_t)a * (OLED_W - 1) / dur), 36, 9, 1);
        oled_vline((int)((uint64_t)bb * (OLED_W - 1) / dur), 36, 9, 1);
    }

    snprintf(b, sizeof b, "%u.%02ux", g_set.speed_x100 / 100u, g_set.speed_x100 % 100u);
    int xe = oled_text(0, 46, b, 1);
    if (g_app.knob == KNOB_SPEED) oled_invert_rect(0, 45, xe, 9);
    snprintf(b, sizeof b, "Vol %u", g_set.volume);
    int xv = OLED_W - oled_text_width(b, 1);
    oled_text(xv, 46, b, 1);
    if (g_app.knob == KNOB_VOLUME) oled_invert_rect(xv - 1, 45, OLED_W - xv + 1, 9);
    /* last practice score next to the speed; 255 = no practice yet
     * 速度旁显示上次练习得分；255 = 尚未练习 */
    if (g_app.last_score != 255) { snprintf(b, sizeof b, "S%u", g_app.last_score); oled_text(56, 46, b, 1); }
    if (engine_route() == ROUTE_BT && g_app.bt_conn < BT_CONNECTED) oled_text(0, 56, "BT not connected", 1);
    else if (g_set.gap_mode && !app_gap_active()) oled_text(0, 56, "gap mode", 1);
    draw_gap(56);
}

/* ------------------------------------------------------------- practice */
/* 练习 */
/* Comparison result as a strip of CMP_TIMELINE_BINS bins, 2 px each (64 x 2
 * = full 128 px width), y..y+8:
 *   OK frame  : thin line in the middle     MISMATCH : full-height block
 *   MISSING   : dotted column (you skipped)  EXTRA    : medium block (you added)
 * The selected error segment is underlined at y+11, scaled by its position
 * in the reference phrase.
 * 比对结果显示为 CMP_TIMELINE_BINS 个格子组成的条带，每格 2 px（64 x 2 = 整个 128 px
 * 宽），位于 y..y+8：
 *   OK frame：中间的一条细线            MISMATCH：满高的方块
 *   MISSING ：点状列（你漏说了）         EXTRA   ：中等高度的方块（你多说了）
 * 选中的错误片段在 y+11 处加下划线，按其在参考句中的位置缩放。 */
static void draw_timeline(const cmp_result_t *r, int y)
{
    for (unsigned b = 0; b < CMP_TIMELINE_BINS; b++) {
        int x = (int)b * 2;
        switch (r->timeline[b]) {
        case CMP_OK_FRAME: oled_hline(x, y + 4, 2, 1); break;
        case CMP_MISMATCH: oled_rect(x, y, 2, 9, 1, 1); break;
        case CMP_MISSING:  for (int k = 0; k < 9; k += 2) oled_pixel(x + (k & 2 ? 1 : 0), y + k, 1); break;
        case CMP_EXTRA:    oled_rect(x, y + 2, 2, 5, 1, 1); break;
        default: break;
        }
    }
    int s = practice_selected();
    if (s >= 0 && s < r->n_seg) {
        uint32_t a, e;
        practice_phrase(&a, &e);
        uint32_t len = e > a ? e - a : 1u;
        int x0 = (int)((uint64_t)r->seg[s].ref_start_ms * OLED_W / len), x1 = (int)((uint64_t)r->seg[s].ref_end_ms * OLED_W / len);
        oled_hline(x0, y + 11, x1 - x0 + 1, 1);              /* underline the selected part / 给选中部分加下划线 */
    }
}

/* Result sentence (picture: docs/images/screen_practice_words.svg): the
 * subtitle line word-wrapped like draw_wrapped(), wrong words in inverse
 * video, the words of the selected error underlined. If the line needs more
 * than max_lines lines, the window starts at the line holding the selected
 * error (else the first wrong word). 6 px per character, 9 px per line.
 * 结果句子（图：docs/images/screen_practice_words.svg）：字幕行像 draw_wrapped() 一样
 * 按词换行，错误的词反色显示，选中错误所含的词加下划线。若该行需要多于 max_lines 行，
 * 显示窗口从包含选中错误的那一行开始（否则从第一个错误词开始）。每字符 6 px，每行 9 px。 */
static void draw_result_words(const sub_words_t *w, int y, int max_lines)
{
    enum { MAXL = 8 };
    uint8_t ls[MAXL], le[MAXL];                     /* line start / end offsets / 每行的起始 / 结束偏移 */
    int nl = 0;
    const char *t = w->text;
    uint32_t len = (uint32_t)strlen(t), p = 0;
    while (p < len && nl < MAXL) {
        while (p < len && t[p] == ' ') p++;
        if (p >= len) break;
        uint32_t n = 0, last_space = 0;
        while (p + n < len && n < COLS) { if (t[p + n] == ' ') last_space = n; n++; }
        if (p + n < len && last_space) n = last_space;
        ls[nl] = (uint8_t)p;
        le[nl] = (uint8_t)(p + n);
        nl++;
        p += n;
    }
    int sf = -1, sl = -1, focus = -1;
    practice_segment_words(practice_selected(), &sf, &sl);
    if (sf >= 0) focus = sf;
    else for (int k = 0; k < (int)w->n; k++) if (practice_word_bad(k)) { focus = k; break; }
    int top = 0;
    if (focus >= 0) {
        for (int l = 0; l < nl; l++) if (w->w[focus].off >= ls[l] && w->w[focus].off < le[l]) { top = l; break; }
        if (top > nl - max_lines) top = nl - max_lines;
        if (top < 0) top = 0;
    }
    char line[COLS + 1];
    for (int l = top; l < nl && l < top + max_lines; l++) {
        uint32_t n = (uint32_t)(le[l] - ls[l]);
        memcpy(line, t + ls[l], n);
        line[n] = 0;
        oled_text(0, y + (l - top) * 9, line, 1);
    }
    for (int k = 0; k < (int)w->n; k++) {
        const sub_word_t *wd = &w->w[k];
        for (int l = top; l < nl && l < top + max_lines; l++) {
            if (wd->off < ls[l] || wd->off >= le[l]) continue;
            int x = (int)(wd->off - ls[l]) * 6, ly = y + (l - top) * 9;
            int n = (int)(wd->off + wd->len <= le[l] ? wd->len : le[l] - wd->off);
            if (practice_word_bad(k)) oled_invert_rect(x > 0 ? x - 1 : 0, ly - 1, n * 6 + 1, 9);
            if (k >= sf && k <= sl && sf >= 0) oled_hline(x, ly + 8, n * 6 - 1, 1);
        }
    }
}

/* Melody view (picture: docs/images/screen_melody.svg)
 *
 *   Melody 82          words 91
 *   . . .        . . . ._____      <- dotted: the original, solid: you
 *  ______. ._ ._____/'           (both relative to each speaker's own
 *                                    usual pitch, +-12 semitones shown)
 *   ''  '                          <- ticks: more than 3 semitones off
 *   Ending: should rise
 *
 * Contours come from cmp_result_t.melody_ref/user (64 bins, half-semitones).
 * 旋律视图（图：docs/images/screen_melody.svg）。上图中：点线是原声，实线是你
 * （两者都相对于各自说话人平时的音高，显示 +-12 个半音）；刻度标记表示偏差超过 3 个半音；
 * 最后一行是句尾语调提示。轮廓来自 cmp_result_t.melody_ref/user（64 格，单位为半个半音）。 */
#define MEL_Y0   11                             /* plot area top / 绘图区顶部 */
#define MEL_Y1   47                             /* plot area bottom / 绘图区底部 */
/* Half-semitone value -> y. The 36 px plot spans 48 half-semitones
 * (+-12 semitones), i.e. 0.75 px per half-semitone; higher pitch = smaller
 * y. Values outside are clamped to the plot edge.
 * 半个半音值 -> y。36 px 的绘图区覆盖 48 个半个半音（+-12 个半音），即每半个半音
 * 0.75 px；音高越高 y 越小。超出范围的值钳制在绘图区边缘。 */
static int mel_y(int8_t half_st)
{
    int y = (MEL_Y0 + MEL_Y1) / 2 - (int)half_st * (MEL_Y1 - MEL_Y0) / 48;   /* +-24 half-st / +-24 个半个半音 */
    return y < MEL_Y0 ? MEL_Y0 : y > MEL_Y1 ? MEL_Y1 : y;
}

static void draw_melody(const cmp_result_t *r)
{
    char b[32];
    snprintf(b, sizeof b, "Melody %u", r->pitch_score);
    title(b);
    snprintf(b, sizeof b, "words %u", r->score);
    oled_text(OLED_W - oled_text_width(b, 1), 0, b, 1);
    for (int x = 0; x < OLED_W; x += 8) oled_pixel(x, (MEL_Y0 + MEL_Y1) / 2, 1);   /* "usual pitch" line / "平时音高" 参考线 */
    int prev_y = -1;                                    /* -1 = no previous point (gap) / -1 = 没有前一个点（断开） */
    for (unsigned k = 0; k < CMP_TIMELINE_BINS; k++) {
        int x = (int)k * 2;
        int8_t vr = r->melody_ref[k], vu = r->melody_user[k];
        if (vr != CMP_PITCH_NONE) oled_pixel(x, mel_y(vr), 1);                     /* original: dots / 原声：点 */
        if (vu != CMP_PITCH_NONE) {                                                /* you: solid line / 你：实线 */
            int y = mel_y(vu);
            if (prev_y >= 0) oled_vline(x, y < prev_y ? y : prev_y, (y > prev_y ? y - prev_y : prev_y - y) + 1, 1);
            oled_hline(x, y, 2, 1);
            prev_y = y;
        } else prev_y = -1;
        if (vr != CMP_PITCH_NONE && vu != CMP_PITCH_NONE && (vr - vu > 6 || vu - vr > 6))
            oled_hline(x, MEL_Y1 + 2, 2, 1);                                       /* > 3 semitones off / 偏差 > 3 个半音 */
    }
    /* sentence ending: end_ref/end_user are +1 rise, -1 fall, 0 flat
     * (cmp_result_t in practice/compare.h)
     * 句尾：end_ref/end_user 为 +1 上升、-1 下降、0 平（见 practice/compare.h 中的 cmp_result_t） */
    if (!r->end_ref) snprintf(b, sizeof b, "Ending: flat");
    else if (r->end_user == r->end_ref) snprintf(b, sizeof b, "Ending %s - good", intonation_dir_name(r->end_ref));
    else snprintf(b, sizeof b, "Ending: should %s", r->end_ref > 0 ? "rise" : "fall");
    oled_text(0, 54, b, 1);
}

/*
 * Practice screen; what is shown depends on the practice state
 * (app/practice.c):
 *   RECORD           : "Speak now", live mic level bar (-60..0 dBFS), time
 *   other non-result : big state text (LISTEN, YOUR TURN, ...), the
 *                      listen progress, and the subtitle line if any
 *   RESULT / REPLAY  : score, number of errors, your speed relative to the
 *                      original, timeline, selected error, key hints;
 *                      or the melody view (MENU toggles it)
 * 练习界面；显示内容取决于练习状态（app/practice.c）：
 *   RECORD      ："Speak now"，实时麦克风电平条（-60..0 dBFS），时间
 *   其他非结果态：大号状态文字（LISTEN、YOUR TURN 等）、聆听进度，以及字幕行（如有）
 *   RESULT / REPLAY：得分、错误数、你相对原声的语速、时间线、选中的错误、按键提示；
 *                    或旋律视图（MENU 切换）
 */
static void draw_practice(void)
{
    char b[32];
    uint32_t a, e;                                      /* phrase start / end, ms / 短句起点 / 终点，ms */
    practice_phrase(&a, &e);
    pr_state_t st = practice_state();
    /* the title says where the phrase came from (practice.h, phrase_src_t):
     * "Practice" = found by the pause detector, "Line" = a subtitle line,
     * "A-B" = the A-B range, "Review" = from the review list. Max. 15
     * characters, so it does not run into the speed at the top right.
     * 标题说明短句的来源（practice.h，phrase_src_t）："Practice" = 由停顿检测找到，
     * "Line" = 一条字幕，"A-B" = A-B 区间，"Review" = 来自复习列表。最多 15 个字符，
     * 以免与右上角的速度重叠。 */
    static const char *const src[] = { "Practice", "Line", "A-B", "Review" };
    /* "& 3u" keeps the index inside src[] even for an unexpected value;
     * the time is the phrase start as s.d (one decimal)
     * "& 3u" 保证即使出现意外值，下标也在 src[] 之内；时间是短句起点，格式 s.d（一位小数） */
    snprintf(b, sizeof b, "%s %lu.%lus", src[practice_phrase_source() & 3u], (unsigned long)(a / 1000u), (unsigned long)(a / 100u % 10u));
    if (st == PR_RESULT && practice_view() == PRV_MELODY && practice_result()->pitch_valid) {
        draw_melody(practice_result());
        return;
    }
    title(b);
    snprintf(b, sizeof b, "%u.%02ux", g_set.speed_x100 / 100u, g_set.speed_x100 % 100u);
    oled_text(OLED_W - oled_text_width(b, 1), 0, b, 1);

    if (st == PR_RECORD) {
        oled_text_center(14, "Speak now", 2);
        int lvl = rec_level_db() + 60;                      /* -60..0 dB -> 0..60 */
        lvl = lvl < 0 ? 0 : lvl > 60 ? 60 : lvl;
        oled_progress(4, 34, OLED_W - 8, 8, (uint32_t)lvl, 60);
        fmt_time(b, sizeof b, rec_ms());
        oled_text_center(46, b, 1);
        oled_text_center(56, rec_state() == REC_WAITING ? "waiting for voice" : "stops when you pause", 1);
        return;
    }
    if (st != PR_RESULT && st != PR_REPLAY_REF && st != PR_REPLAY_USER) {
        oled_text_center(22, practice_state_text(), 2);
        if (st == PR_LISTEN) oled_progress(4, 44, OLED_W - 8, 6, engine_pos_ms() > a ? engine_pos_ms() - a : 0u, e - a);
        if (st == PR_PREPARE && engine_route() == ROUTE_BT) oled_text_center(48, "opening headset mic", 1);
        /* the sentence to repeat, if the file has subtitles
         * 要跟读的句子（如果文件有字幕） */
        struct sub_s *subs = app_subtitles();
        /* +150 ms: look inside the line, not at its very start (lookup edge)
         * +150 ms：查找该句内部，而不是正好在其起点（查找边界） */
        const char *txt = subs && practice_phrase_source() == PHRASE_SUBTITLE ? sub_text_at(subs, a + 150u) : 0;
        if (txt && *txt && st != PR_PREPARE) draw_wrapped(txt, 52, 1);
        return;
    }

    const cmp_result_t *r = practice_result();
    if (r->status == CMP_NO_SPEECH_USER) { oled_text_center(20, "No voice heard", 1); oled_text_center(32, "PLAY: try again", 1); return; }
    if (r->status != CMP_OK)             { oled_text_center(20, "Nothing to compare", 1); oled_text_center(32, "NEXT: next phrase", 1); return; }

    snprintf(b, sizeof b, "%u", r->score);
    oled_text(0, 12, b, 2);
    if (r->n_seg) snprintf(b, sizeof b, "%u to fix", r->n_seg);
    else snprintf(b, sizeof b, "Perfect!");
    oled_text(40, 12, b, 1);
    /* speed_ratio = your duration / original duration (compare.h), so your
     * speed = 1 / ratio, printed as x.yy; guarded against 0
     * speed_ratio = 你的时长 / 原声时长（compare.h），所以你的语速 = 1 / ratio，
     * 以 x.yy 打印；防止除以 0 */
    snprintf(b, sizeof b, "you %u.%02ux", (unsigned)(100.0f / (r->speed_ratio > 0.01f ? r->speed_ratio : 1.0f)) / 100u,
             (unsigned)(100.0f / (r->speed_ratio > 0.01f ? r->speed_ratio : 1.0f)) % 100u);
    oled_text(40, 21, b, 1);
    if (r->pitch_valid) {                                   /* melody score, top right / 旋律得分，右上角 */
        snprintf(b, sizeof b, "mel %u", r->pitch_score);
        oled_text(OLED_W - oled_text_width(b, 1), 12, b, 1);
    }
    int s = practice_selected();
    const sub_words_t *words = practice_words();
    if (words) {
        /* subtitle line with the wrong words marked instead of the timeline;
         * "est" = word times estimated (no word time tags in the file)
         * 显示标出错误词的字幕行，代替时间线；"est" = 词的时间是估算的（文件中没有逐词时间标签） */
        if (!words->n_exact) oled_text(OLED_W - oled_text_width("est", 1), 21, "est", 1);
        int replay = st == PR_REPLAY_REF || st == PR_REPLAY_USER;
        draw_result_words(words, 30, replay ? 2 : 3);       /* lines y 30, 39, 48 / 各行 y 为 30、39、48 */
        if (replay) oled_text(0, 48, st == PR_REPLAY_REF ? "> original" : "> your voice", 1);
        oled_text(0, 57, r->n_seg ? "REC:hear 2x:mine" : r->pitch_valid ? "MENU:melody NEXT:go" : "NEXT:go on", 1);
        return;
    }
    draw_timeline(r, 31);

    if (st == PR_REPLAY_REF)       oled_text(0, 46, "> original", 1);
    else if (st == PR_REPLAY_USER) oled_text(0, 46, "> your voice", 1);
    else if (s >= 0) {
        const cmp_segment_t *g = &r->seg[s];
        snprintf(b, sizeof b, "%d/%u %s %lu.%lus", s + 1, r->n_seg, cmp_kind_name(g->kind),
                 (unsigned long)(g->ref_start_ms / 1000u), (unsigned long)(g->ref_start_ms / 100u % 10u));
        oled_text(0, 46, b, 1);
    }
    oled_text(0, 56, r->n_seg ? "REC:hear 2x:mine" : r->pitch_valid ? "MENU:melody NEXT:go" : "NEXT:go on", 1);
}

/* ---------------------------------------------------------- list screens */
/* 列表界面 */
/* Main menu. k_menu[] and the M_xxx enum must stay in the same order.
 * 主菜单。k_menu[] 与 M_xxx 枚举的顺序必须保持一致。 */
static const char *const k_menu[] = {
    "Files", "Review (due today)", "Bluetooth", "Vibration timer", "Bookmarks", "Settings",
    "Statistics", "Voice memo", "About", "Power off",
};
enum { M_FILES, M_REVIEW, M_BT, M_TIMER, M_BOOKMARKS, M_SETTINGS, M_STATS, M_MEMO, M_ABOUT, M_OFF };
#define MENU_N ((int)(sizeof k_menu / sizeof k_menu[0]))

/* One Settings row. Exactly one of u8 / u16 points at the value (usually a
 * g_set field). min/max clamp the value, step is per knob detent. names
 * (optional) shows text instead of a number: names[value], so it needs
 * max + 1 entries; OK then cycles through them.
 * 一个设置行。u8 / u16 中恰好有一个指向该值（通常是 g_set 的字段）。min/max 钳制取值，
 * step 是旋钮每格的步长。names（可选）用文本代替数字显示：names[value]，因此需要
 * max + 1 个条目；此时按 OK 会循环切换。 */
typedef struct { const char *label; uint8_t *u8; uint16_t *u16; int min, max, step; const char *const *names; } set_item_t;
static const char *const k_onoff[] = { "off", "on" };
static const char *const k_repeat[] = { "off", "file", "folder", "shuffle" };
static const char *const k_mic[] = { "auto", "headset", "on-board" };
static rtc_time_t s_clock;
static uint8_t s_clk_h, s_clk_m;                /* clock rows: RTC copy taken when Settings opens / 时钟行：打开设置界面时拷贝的 RTC 值 */

/* Settings screen rows (a subset of the config.ini keys).
 * HINT: to show a new setting here, add a row with a pointer to its g_set
 *       field; item_set() then clamps it and calls settings_changed().
 *       If the new setting must take effect at once, apply it in
 *       item_set() like vibration and contrast.
 * "2x click ms" takes effect at once: app.c re-applies the click timings
 * whenever g_set changes. "Mic gain dB" moves through the codec's 4 boost
 * steps (0/13/20/29 dB), see ui_list_encoder().
 * 设置界面的行（config.ini 键的一个子集）。
 * 提示：要在这里显示一个新设置，添加一行并指向其 g_set 字段；item_set() 会钳制取值
 *       并调用 settings_changed()。若新设置必须立即生效，像振动和对比度那样
 *       在 item_set() 中应用它。
 * "2x click ms"（双击时长）立即生效：每当 g_set 改变，app.c 都会重新应用点击时序。
 * "Mic gain dB" 在编解码器的 4 档增益（0/13/20/29 dB）之间切换，见 ui_list_encoder()。 */
static const set_item_t k_set[] = {
    { "Repeat",        &g_set.repeat_mode, 0, 0, 3, 1, k_repeat },
    { "Resume",        &g_set.resume, 0, 0, 1, 1, k_onoff },
    { "Speed step",    &g_set.speed_step, 0, 1, 25, 1, 0 },
    { "Skip sec",      0, &g_set.skip_s, 1, 60, 1, 0 },
    { "2x click ms",   0, &g_set.double_click_ms, 150, 800, 25, 0 },
    { "Vibration",     &g_set.vib_enabled, 0, 0, 1, 1, k_onoff },
    { "Vib strength",  &g_set.vib_strength, 0, 30, 100, 10, 0 },
    { "Strictness",    0, &g_set.sensitivity_x100, 50, 200, 10, 0 },
    { "Pass score",    &g_set.pass_score, 0, 0, 100, 5, 0 },
    { "Auto next",     &g_set.practice_auto_next, 0, 0, 1, 1, k_onoff },
    { "End pause ms",  0, &g_set.end_silence_ms, 500, 4000, 100, 0 },
    { "Beep",          &g_set.beep, 0, 0, 1, 1, k_onoff },
    { "Melody check",  &g_set.pitch_feedback, 0, 0, 1, 1, k_onoff },
    { "Gap mode",      &g_set.gap_mode, 0, 0, 1, 1, k_onoff },
    { "Gap length %",  0, &g_set.gap_percent, 50, 300, 10, 0 },
    { "Subtitles",     &g_set.subtitles, 0, 0, 1, 1, k_onoff },
    { "Mic",           &g_set.mic_source, 0, 0, 2, 1, k_mic },
    { "Mic gain dB",   &g_set.mic_gain_db, 0, 0, 29, 1, 0 },
    { "Keep attempts", &g_set.keep_attempts, 0, 0, 1, 1, k_onoff },
    { "Auto off min",  &g_set.auto_off_min, 0, 0, 120, 5, 0 },
    { "USB drive",     &g_set.usb_drive, 0, 0, 1, 1, k_onoff },
    { "USB keyboard",  &g_set.usb_keys, 0, 0, 1, 1, k_onoff },
    { "Contrast",      &g_set.contrast, 0, 1, 255, 16, 0 },
    { "Clock hour",    &s_clk_h, 0, 0, 23, 1, 0 },
    { "Clock min",     &s_clk_m, 0, 0, 59, 1, 0 },
};
#define SET_N ((int)(sizeof k_set / sizeof k_set[0]))

static int  s_timer_mode = VT_INTERVAL, s_timer_min = 25;   /* Timer screen edits / 定时器界面的编辑值 */
static uint32_t s_bm[8];                        /* bookmarks of the open file, ms / 当前打开文件的书签，ms */
static int  s_bm_n;

static int item_value(const set_item_t *it) { return it->u8 ? *it->u8 : *it->u16; }

/* Store a new (clamped) value. The clock rows write the RTC directly
 * (seconds reset to 0) and are not settings. For the others, the settings
 * that need a driver call are re-applied (cheap, so all of them every
 * time), then the save is scheduled.
 * 存入一个新值（已钳制）。时钟行直接写 RTC（秒清零），它们不是设置项。对其他行，
 * 需要调用驱动的设置会被重新应用（开销小，所以每次全部应用），然后安排保存。 */
static void item_set(const set_item_t *it, int v)
{
    if (v < it->min) v = it->min;
    if (v > it->max) v = it->max;
    if (it->u8) *it->u8 = (uint8_t)v; else *it->u16 = (uint16_t)v;
    if (it->u8 == &s_clk_h || it->u8 == &s_clk_m) {
        rtc_get(&s_clock);
        s_clock.hour = s_clk_h; s_clock.min = s_clk_m; s_clock.sec = 0;
        rtc_set(&s_clock);
        return;
    }
    vibra_set_strength(g_set.vib_strength);
    vibra_enable(g_set.vib_enabled);
    oled_set_contrast(g_set.contrast);
    settings_changed();
}

/* Read the bookmarks of the open file from bookmarks.csv (lines
 * "path,ms,date", written by add_bookmark() in app.c). A line matches if it
 * starts with exactly the engine path followed by ','. Blocking SD read of
 * the whole file, so it is done once when the screen is opened.
 * 从 bookmarks.csv 读取当前打开文件的书签（每行 "path,ms,date"，由 app.c 中的
 * add_bookmark() 写入）。行以完全相同的引擎路径加 ',' 开头时才匹配。会阻塞地从 SD 读取
 * 整个文件，因此只在打开该界面时做一次。 */
static void load_bookmarks(void)
{
    FIL f;
    char line[192];
    size_t plen = strlen(engine_path());
    s_bm_n = 0;
    if (!plen || f_open(&f, AB_BOOKMARKS, FA_READ) != FR_OK) return;
    while (f_gets(line, sizeof line, &f)) {
        if (strncmp(line, engine_path(), plen) || line[plen] != ',') continue;
        uint32_t ms = (uint32_t)strtoul(line + plen + 1, 0, 10);
        if (s_bm_n == 8) { memmove(s_bm, s_bm + 1, 7 * sizeof s_bm[0]); s_bm_n = 7; }   /* keep the newest 8 / 保留最新的 8 个 */
        s_bm[s_bm_n++] = ms;
    }
    f_close(&f);
}

/* Number of selectable rows on the current list screen (0 = not a list).
 * Files: +1 for the ".." row when not in the root.
 * 当前列表界面可选择的行数（0 = 不是列表）。Files：不在根目录时 ".." 行另加 1。 */
static int list_count(void)
{
    switch (g_app.screen) {
    case SCR_MENU:      return MENU_N;
    case SCR_FILES:     return (int)files_count() + (strcmp(files_dir(), "/") ? 1 : 0);
    case SCR_SETTINGS:  return SET_N;
    case SCR_TIMER:     return 4;
    case SCR_BT:        return 5;
    case SCR_BOOKMARKS: return s_bm_n;
    case SCR_REVIEW:    return s_rv.busy ? 0 : (int)s_rv.n_due;
    default:            return 0;
    }
}

static void draw_menu(void)
{
    title("Menu");
    list_scroll(MENU_N);
    for (int i = 0; i < ROWS && g_app.top + i < MENU_N; i++) row(i, k_menu[g_app.top + i], g_app.top + i == g_app.sel);
}

/* File browser: row 0 is ".." outside the root, so list row k shows file
 * entry k - up. Folders get a trailing '/'. The font is ASCII only:
 * oled_text() draws each byte of a UTF-8 name (accents, CJK) as '?'.
 * 文件浏览器：不在根目录时第 0 行是 ".."，所以列表第 k 行显示第 k - up 个文件条目。
 * 文件夹末尾加 '/'。字体只有 ASCII：oled_text() 会把 UTF-8 文件名（重音字母、中日韩文字）
 * 的每个字节画成 '?'。 */
static void draw_files(void)
{
    char b[40];
    int up = strcmp(files_dir(), "/") ? 1 : 0, n = list_count();
    title(files_dir());
    if (!files_mounted()) { oled_text_center(30, "No microSD card", 1); return; }
    if (!n) { oled_text_center(30, "No .mp3 / .wav here", 1); return; }
    list_scroll(n);
    for (int i = 0; i < ROWS && g_app.top + i < n; i++) {
        int k = g_app.top + i;
        if (up && k == 0) snprintf(b, sizeof b, "..");
        else {
            const file_entry_t *e = files_get((uint32_t)(k - up));
            snprintf(b, sizeof b, "%s%s", e->show, e->is_dir ? "/" : "");
        }
        row(i, b, k == g_app.sel);
    }
}

static void draw_settings(void)
{
    char b[32];
    title("Settings  (knob = change)");
    list_scroll(SET_N);
    for (int i = 0; i < ROWS && g_app.top + i < SET_N; i++) {
        const set_item_t *it = &k_set[g_app.top + i];
        int v = item_value(it);
        /* label padded to 13 chars, value from column 15
         * 标签补齐到 13 个字符，值从第 15 列开始 */
        if (it->names) snprintf(b, sizeof b, "%-13s %s", it->label, it->names[v]);
        else           snprintf(b, sizeof b, "%-13s %d", it->label, v);
        row(i, b, g_app.top + i == g_app.sel);
    }
}

/* Timer screen: rows 0..2 are edited with the knob (ui_list_encoder),
 * row 3 starts/stops with OK (timer_ok). Bottom line: live status.
 * 定时器界面：第 0..2 行用旋钮编辑（ui_list_encoder），第 3 行按 OK 启动/停止
 * （timer_ok）。最底行：实时状态。 */
static void draw_timer(void)
{
    char b[32];
    title("Vibration timer");
    snprintf(b, sizeof b, "Mode    %s", vt_mode_name((vt_mode_t)s_timer_mode));          row(0, b, g_app.sel == 0);
    snprintf(b, sizeof b, "Minutes %d", s_timer_min);                                     row(1, b, g_app.sel == 1);
    snprintf(b, sizeof b, "Alarm   %02u:%02u", g_set.alarm_hour, g_set.alarm_min);         row(2, b, g_app.sel == 2);
    row(3, vt_mode() == VT_OFF ? "[ Start ]" : "[ Stop ]", g_app.sel == 3);
    vt_status(b, sizeof b);
    oled_text(4, 56, b, 1);
}

static void draw_bt(void)
{
    /* names indexed by g_app.bt_conn (BT_xxx state order in bt_module.h)
     * 以 g_app.bt_conn 为下标的名称（顺序同 bt_module.h 中的 BT_xxx 状态） */
    static const char *const st[] = { "idle", "searching", "connecting", "connected", "playing", "voice/mic" };
    char b[32];
    snprintf(b, sizeof b, "BT: %s", g_app.bt_conn < 6 ? st[g_app.bt_conn] : "?");
    title(g_app.bt_ok ? b : "BT: module not answering");
    row(0, "Connect last headset", g_app.sel == 0);
    row(1, "Pair new headset", g_app.sel == 1);
    snprintf(b, sizeof b, "Mode: %s", g_app.bt_mode == LINK_MODE_HFP ? "voice + mic" : "music");
    row(2, b, g_app.sel == 2);
    row(3, "Disconnect", g_app.sel == 3);
    row(4, "Forget all headsets", g_app.sel == 4);
    /* peer name over the bottom row, only while that row is not selected
     * 对端名称覆盖显示在最底行上，仅当该行未被选中时 */
    if (g_app.bt_peer[0] && g_app.sel < 3) { oled_rect(0, 54, OLED_W, 10, 1, 0); oled_text(4, 55, g_app.bt_peer, 1); }
}

static void draw_bookmarks(void)
{
    char b[24], t[12];
    title("Bookmarks");
    if (!s_bm_n) { oled_text_center(26, "None for this file", 1); oled_text_center(38, "MENU 2x = add", 1); return; }
    list_scroll(s_bm_n);
    for (int i = 0; i < ROWS && g_app.top + i < s_bm_n; i++) {
        fmt_time(t, sizeof t, s_bm[g_app.top + i]);
        snprintf(b, sizeof b, "%d. %s", g_app.top + i + 1, t);
        row(i, b, g_app.top + i == g_app.sel);
    }
}

/* Review list (picture: docs/images/screen_review.svg)
 *   Review: 3 due
 *   unit1     0:12  55 B0      name (7 chars, no extension), position,
 *   unit1     1:40  72 B0      last score, Leitner box
 *   unit3     0:03  90 B2
 * 复习列表（图：docs/images/screen_review.svg）。每行：名称（7 个字符，无扩展名）、
 * 位置、上次得分、莱特纳盒（Leitner box）编号。 */
static void draw_review(void)
{
    char b[40], t[12];
    if (s_rv.busy) { title("Review"); oled_text_center(28, "Reading history...", 1); return; }
    if (!s_rv.n) { title("Review"); oled_text_center(22, "No practice yet.", 1); oled_text_center(34, "PRACTICE on a phrase", 1); oled_text_center(44, "to start", 1); return; }
    snprintf(b, sizeof b, "Review: %lu due", (unsigned long)s_rv.n_due);
    title(b);
    if (!s_rv.n_due) { oled_text_center(26, "All caught up!", 1); oled_text_center(38, "Come back tomorrow", 1); return; }
    list_scroll((int)s_rv.n_due);
    for (int i = 0; i < ROWS && g_app.top + i < (int)s_rv.n_due; i++) {
        /* due[] holds indexes into item[], most urgent first
         * due[] 存放 item[] 的下标，最紧急的在前 */
        const review_item_t *it = &s_rv.item[s_rv.due[g_app.top + i]];
        char name[sizeof it->name];
        memcpy(name, it->name, sizeof name);
        name[sizeof name - 1u] = 0;
        char *dot = strrchr(name, '.');
        if (dot && dot != name) *dot = 0;                   /* "unit3.mp3" -> "unit3" */
        fmt_time(t, sizeof t, it->start_ms);
        snprintf(b, sizeof b, "%-7.7s %5.5s %3u B%u", name, t, it->last_score, it->box);   /* 20 chars = 120 px, from x 4 / 20 个字符 = 120 px，从 x 4 开始 */
        row(i, b, g_app.top + i == g_app.sel);
    }
}

/* Practise due entry i: get its file path from stats.csv, open the file
 * paused at the phrase, then start practice on the stored range.
 * engine_path() differing from path means app_open_file() failed.
 * 练习第 i 个到期条目：从 stats.csv 取得其文件路径，打开该文件并暂停在该短句处，
 * 然后在保存的区间上开始练习。engine_path() 与 path 不同说明 app_open_file() 失败。 */
static void review_pick(int i)
{
    char path[128];
    if (i < 0 || (uint32_t)i >= s_rv.n_due) return;
    const review_item_t *it = &s_rv.item[s_rv.due[i]];
    if (review_item_path(AB_STATS, it, path, sizeof path) != 0) { app_toast("History unreadable"); return; }
    app_open_file(path, it->start_ms, 0);
    if (strcmp(engine_path(), path)) { app_toast("File not found"); return; }
    practice_start_range(it->start_ms, it->start_ms + it->len_ms, PHRASE_REVIEW);
}

/* Start reading stats.csv for the Review list (non-blocking: the reading
 * is done step by step in ui_process()) and switch to the Review screen.
 * Called from the menu (autostart 0) and RC_REVIEW (autostart 1).
 * 开始为复习列表读取 stats.csv（非阻塞：读取在 ui_process() 中逐步完成），并切换到
 * 复习界面。由菜单（autostart 0）和 RC_REVIEW（autostart 1）调用。 */
void ui_review_open(int autostart)
{
    rtc_time_t t;
    rtc_get(&t);
    review_begin(&s_rv, AB_STATS, review_day_number(t.year, t.month, t.day), g_set.pass_score);
    s_rv_autostart = autostart;
    g_app.screen = SCR_REVIEW;
    g_app.sel = g_app.top = 0;
}

/* The card is going away (removed, or lent to a computer over USB): stop
 * reading stats.csv and forget the due list, which belongs to that card.
 * 卡即将离开（被拔出，或经 USB 借给电脑）：停止读取 stats.csv，并丢弃属于该卡的到期列表。 */
void ui_card_released(void)
{
    if (s_rv.busy) afile_close(&s_rv.f);
    s_rv.busy = 0;
    s_rv.n = 0;
    s_rv.n_due = 0;
    s_rv_autostart = 0;
}

/* Every main-loop pass: background work of a screen. Today only the
 * Review list: review_step() reads a bounded chunk of stats.csv per call
 * and returns nonzero while not finished.
 * HINT: use the same pattern (begin + step + busy flag) for any new screen
 *       that needs to read a big file; never read it all in one pass.
 * 每一轮主循环：界面的后台工作。目前只有复习列表：review_step() 每次调用读取
 * stats.csv 的有限一块，未完成时返回非零。
 * 提示：任何需要读取大文件的新界面都用同样的模式（begin + step + busy 标志）；
 *       绝不要在一轮中全部读完。 */
void ui_process(void)
{
    if (!s_rv.busy) return;
    if (review_step(&s_rv)) return;                         /* still reading the log / 仍在读取日志 */
    if (s_rv_autostart) {
        s_rv_autostart = 0;
        if (s_rv.n_due) review_pick(0);
        else app_toast("Nothing to review");
    }
}

/* Session statistics from g_app (counters updated by practice.c).
 * 来自 g_app 的本次会话统计（计数器由 practice.c 更新）。 */
static void draw_stats(void)
{
    char b[32];
    title("Statistics");
    snprintf(b, sizeof b, "Today: %lu tries", (unsigned long)g_app.session_attempts);         oled_text(0, 14, b, 1);
    snprintf(b, sizeof b, "Average score: %lu", (unsigned long)(g_app.session_attempts ? g_app.session_score_sum / g_app.session_attempts : 0u));
    oled_text(0, 24, b, 1);
    snprintf(b, sizeof b, "Practised: %lu min", (unsigned long)(g_app.practice_ms_today / 60000u)); oled_text(0, 34, b, 1);
    snprintf(b, sizeof b, "All time: %lu tries", (unsigned long)g_app.total_attempts);        oled_text(0, 44, b, 1);
    oled_text(0, 55, "Details: stats.csv", 1);
}

/* About: version and a hardware health summary (useful without a UART):
 * SD/codec/BT ok, engine/I2S rates, underruns (xrun), battery, I2C, RTC
 * (LSI = no 32 kHz crystal, clock drifts), Bluetooth error counters.
 * 关于：版本和硬件健康摘要（没有 UART 时很有用）：SD/编解码器/蓝牙是否正常、引擎/I2S
 * 速率、欠载次数（xrun）、电池、I2C、RTC（LSI = 没有 32 kHz 晶振，时钟会漂移）、
 * 蓝牙错误计数。 */
static void draw_about(void)
{
    char b[32];
    rtc_time_t t;
    rtc_get(&t);
    snprintf(b, sizeof b, "%s v%u.%u", FW_NAME, FW_VERSION_MAJOR, FW_VERSION_MINOR);           title(b);
    snprintf(b, sizeof b, "SD %s  Codec %s  BT %s", g_app.sd_ok ? "ok" : "--", g_app.codec_ok ? "ok" : "--", g_app.bt_ok ? "ok" : "--");
    oled_text(0, 13, b, 1);
    snprintf(b, sizeof b, "Audio %lu/%lu Hz xrun %lu", (unsigned long)engine_out_rate(), (unsigned long)i2s_audio_rate(),
             (unsigned long)engine_underruns());
    oled_text(0, 23, b, 1);
    snprintf(b, sizeof b, "Batt %u mV  I2C err %lu", g_app.battery_mv, (unsigned long)i2c_error_count());
    oled_text(0, 33, b, 1);
    snprintf(b, sizeof b, "%04u-%02u-%02u %02u:%02u%s", t.year, t.month, t.day, t.hour, t.min, rtc_using_lsi() ? " LSI" : "");
    oled_text(0, 43, b, 1);
    snprintf(b, sizeof b, "BT err %lu  app err %lu", (unsigned long)bt_errors(), (unsigned long)bt_remote_errors());
    oled_text(0, 53, b, 1);
}

/* USB drive: the computer has the card. Traffic counters show that copying
 * is going on; "*" blinks on every SCSI command.
 * U盘：卡由电脑使用。流量计数器显示拷贝正在进行；每条 SCSI 命令 "*" 闪一下。 */
static void draw_usb(void)
{
    char b[32];
    static uint32_t s_cmds;
    uint32_t c = msc_commands();
    title(c != s_cmds ? "USB drive  *" : "USB drive");
    s_cmds = c;
    oled_text_center(14, usb_suspended() ? "Computer asleep" : "Copy files on the PC", 1);
    snprintf(b, sizeof b, "Read  %lu.%lu MB", (unsigned long)(msc_kib_read() / 1024u),
             (unsigned long)(msc_kib_read() % 1024u * 10u / 1024u));
    oled_text(16, 25, b, 1);
    snprintf(b, sizeof b, "Wrote %lu.%lu MB", (unsigned long)(msc_kib_written() / 1024u),
             (unsigned long)(msc_kib_written() % 1024u * 10u / 1024u));
    oled_text(16, 35, b, 1);
    oled_text_center(46, "Eject on PC, unplug", 1);
    oled_text_center(56, "Hold MENU: stop USB", 1);
}

static void draw_record(void)
{
    char b[24];
    title("Voice memo");
    oled_text_center(14, "REC", 2);
    fmt_time(b, sizeof b, rec_ms());
    oled_text_center(32, b, 1);
    int lvl = rec_level_db() + 60;
    oled_progress(4, 42, OLED_W - 8, 6, (uint32_t)(lvl < 0 ? 0 : lvl > 60 ? 60 : lvl), 60);
    oled_text_center(54, "PLAY = stop & save", 1);
}

/* ------------------------------------------------------------- public */
/* 公共函数 */
/* Boot logo. The only place that flushes a whole frame at once (blocking,
 * fine before audio starts).
 * 开机标志。唯一一处一次性刷新整帧的地方（阻塞，在音频启动之前没问题）。 */
void ui_splash(void)
{
    oled_clear();
    oled_text_center(14, "Audio", 2);
    oled_text_center(32, "Buddy", 2);
    oled_text_center(54, "listen - repeat - learn", 1);
    oled_request_flush();
    while (oled_flush_step()) { }
}

/* Redraw the current screen into the frame buffer (every 100 ms from
 * app_loop). Unknown screens fall back to the player.
 * 把当前界面重绘到帧缓冲区（由 app_loop 每 100 ms 调用）。未知界面回退到播放器。 */
void ui_render(void)
{
    oled_clear();
    switch (g_app.screen) {
    case SCR_PLAYER:    draw_player(); break;
    case SCR_PRACTICE:  draw_practice(); break;
    case SCR_MENU:      draw_menu(); break;
    case SCR_FILES:     draw_files(); break;
    case SCR_SETTINGS:  draw_settings(); break;
    case SCR_TIMER:     draw_timer(); break;
    case SCR_BT:        draw_bt(); break;
    case SCR_BOOKMARKS: draw_bookmarks(); break;
    case SCR_STATS:     draw_stats(); break;
    case SCR_ABOUT:     draw_about(); break;
    case SCR_RECORD:    draw_record(); break;
    case SCR_REVIEW:    draw_review(); break;
    case SCR_USB:       draw_usb(); break;
    default:            draw_player(); break;
    }
    draw_toast();
}

/* Switch screen and reset the list position.
 * 切换界面并重置列表位置。 */
static void go(screen_t s)
{
    g_app.screen = s;
    g_app.sel = 0;
    g_app.top = 0;
}

/* OK on a main-menu row. Some entries prepare the next screen's data first
 * (timer edit values, bookmarks, a snapshot of the clock for Settings).
 * 在主菜单某行上按 OK。有些条目会先准备下一个界面的数据（定时器编辑值、书签、
 * 给设置界面用的时钟快照）。 */
static void menu_ok(void)
{
    switch (g_app.sel) {
    case M_FILES:     go(SCR_FILES); break;
    case M_REVIEW:    ui_review_open(0); break;
    case M_BT:        go(SCR_BT); break;
    case M_TIMER:     go(SCR_TIMER); s_timer_mode = vt_mode() != VT_OFF ? vt_mode() : VT_INTERVAL; s_timer_min = g_set.vib_minutes; break;
    case M_BOOKMARKS: load_bookmarks(); go(SCR_BOOKMARKS); break;
    case M_SETTINGS:  rtc_get(&s_clock); s_clk_h = s_clock.hour; s_clk_m = s_clock.min; go(SCR_SETTINGS); break;
    case M_STATS:     go(SCR_STATS); break;
    case M_MEMO:      go(SCR_PLAYER); app_remote(RC_RECORD, 0); break;
    case M_ABOUT:     go(SCR_ABOUT); break;
    case M_OFF:       app_power_off(); break;
    default: break;
    }
}

/* OK in the file browser: ".." goes up, a folder is entered, a file is
 * opened, played, and the player screen shown.
 * 在文件浏览器中按 OK：".." 返回上一级，文件夹则进入，文件则打开、播放并显示播放器界面。 */
static void files_ok(void)
{
    int up = strcmp(files_dir(), "/") ? 1 : 0;
    char path[128];
    if (up && g_app.sel == 0) { files_up(); g_app.sel = g_app.top = 0; return; }
    uint32_t i = (uint32_t)(g_app.sel - up);
    const file_entry_t *e = files_get(i);
    if (!e) return;
    if (e->is_dir) { files_enter(i); g_app.sel = g_app.top = 0; return; }
    files_path(i, path, sizeof path);
    app_open_file(path, 0, 1);
    go(SCR_PLAYER);
}

/* OK on the Timer screen: only the Start/Stop row (3) acts.
 * 在定时器界面按 OK：只有 Start/Stop 行（3）有作用。 */
static void timer_ok(void)
{
    if (g_app.sel != 3) return;
    if (vt_mode() != VT_OFF) { vt_stop(); app_toast("Timer stopped"); return; }
    vt_start((vt_mode_t)s_timer_mode, (uint16_t)s_timer_min);
    vibra_play(VIB_SHORT);
    app_toast("%s started", vt_mode_name((vt_mode_t)s_timer_mode));
}

/* OK on the Bluetooth screen; row order must match draw_bt(). The module
 * commands are queued; the result shows up later via BT events.
 * 在蓝牙界面按 OK；行的顺序必须与 draw_bt() 一致。模块命令会排队；
 * 结果稍后通过蓝牙事件体现。 */
static void bt_ok(void)
{
    uint8_t m;
    switch (g_app.sel) {
    case 0: bt_connect_last(); app_toast("Connecting..."); break;
    case 1: bt_pair(); app_toast("Put headset in pairing"); break;
    case 2: m = g_app.bt_mode == LINK_MODE_HFP ? LINK_MODE_A2DP : LINK_MODE_HFP; app_bt_set_mode(m); break;
    case 3: bt_disconnect(); break;
    case 4: bt_forget_all(); app_toast("All headsets forgotten"); break;
    default: break;
    }
}

/*
 * Button on a list screen (called by on_button() in app.c).
 *   key: UI_KEY_xxx (app.c maps PLAY/knob = OK, MENU = BACK, NEXT = DOWN,
 *        PREV = UP, PRACTICE = ALT; ALT is not used by any list yet)
 *   e  : click event. Long-press BACK jumps straight to the player.
 *        LONG and REPEAT are accepted so holding UP/DOWN scrolls.
 *        Two quick presses of NEXT/PREV arrive as one CLICK_DOUBLE (their
 *        detectors wait for doubles), so UP/DOWN move by the press count;
 *        other keys ignore double/triple clicks.
 * After any key the selection is re-clamped to the list length.
 * 列表界面上的按键（由 app.c 中的 on_button() 调用）。
 *   key：UI_KEY_xxx（app.c 映射：PLAY/旋钮 = OK，MENU = BACK，NEXT = DOWN，
 *        PREV = UP，PRACTICE = ALT；目前还没有列表使用 ALT）
 *   e  ：点击事件。长按 BACK 直接跳到播放器。接受 LONG 和 REPEAT，因此按住 UP/DOWN
 *        会持续滚动。快速按两次 NEXT/PREV 会作为一个 CLICK_DOUBLE 到达（它们的检测器
 *        会等待双击），所以 UP/DOWN 按按压次数移动；其他按键忽略双击/三击。
 * 任何按键之后，选中项都会重新钳制到列表长度之内。
 */
void ui_list_button(int key, click_event_t e)
{
    if (e == CLICK_LONG && key == UI_KEY_BACK) { go(SCR_PLAYER); return; }
    if ((key == UI_KEY_UP || key == UI_KEY_DOWN) && (e == CLICK_DOUBLE || e == CLICK_TRIPLE)) {
        int n = e == CLICK_DOUBLE ? 2 : 3;
        g_app.sel += key == UI_KEY_UP ? -n : n;
        list_scroll(list_count());
        return;
    }
    if (e != CLICK_SINGLE && e != CLICK_REPEAT && e != CLICK_LONG) return;
    switch (key) {
    case UI_KEY_UP:   g_app.sel--; break;
    case UI_KEY_DOWN: g_app.sel++; break;
    case UI_KEY_BACK:
        if (g_app.screen == SCR_FILES && strcmp(files_dir(), "/")) { files_up(); g_app.sel = g_app.top = 0; }
        else go(g_app.screen == SCR_MENU ? SCR_PLAYER : SCR_MENU);
        break;
    case UI_KEY_OK:
        switch (g_app.screen) {
        case SCR_MENU:      menu_ok(); break;
        case SCR_FILES:     files_ok(); break;
        case SCR_TIMER:     timer_ok(); break;
        case SCR_BT:        bt_ok(); break;
        /* settings with names (on/off, lists): OK cycles to the next value
         * 带名称的设置（on/off、列表）：OK 循环切换到下一个值 */
        case SCR_SETTINGS:  { const set_item_t *it = &k_set[g_app.sel]; if (it->names) item_set(it, (item_value(it) + 1) % (it->max + 1)); } break;
        case SCR_BOOKMARKS: if (s_bm_n) { engine_seek_ms(s_bm[g_app.sel]); engine_play(); go(SCR_PLAYER); } break;
        case SCR_REVIEW:    if (!s_rv.busy) review_pick(g_app.sel); break;
        default:            go(SCR_MENU); break;
        }
        break;
    default: break;
    }
    list_scroll(list_count());
}

/* Knob on a list screen: changes the value of the selected row on Settings
 * and on the Timer screen (rows 0..2), scrolls everywhere else.
 * Turn the knob = change, NEXT/PREV = move between rows.
 * 列表界面上的旋钮：在设置界面和定时器界面（第 0..2 行）上修改选中行的值，
 * 在其他地方滚动。转动旋钮 = 修改，NEXT/PREV = 在行之间移动。 */
void ui_list_encoder(int32_t d)
{
    if (g_app.screen == SCR_SETTINGS) {
        const set_item_t *it = &k_set[g_app.sel];
        /* mic boost has 4 uneven steps: one detent = one step
         * 麦克风增益有 4 个不均匀的档位：旋钮一格 = 一档 */
        if (it->u8 == &g_set.mic_gain_db) item_set(it, settings_mic_gain_step(item_value(it), d > 0 ? 1 : -1));
        else item_set(it, item_value(it) + (int)d * it->step);
        return;
    }
    if (g_app.screen == SCR_TIMER && g_app.sel <= 2) {
        /* mode cycles VT_INTERVAL..VT_ALARM (1..4); + 4*8 keeps the % operand
         * positive for turns of up to 32 detents backwards
         * 模式在 VT_INTERVAL..VT_ALARM（1..4）之间循环；+ 4*8 保证向回转最多 32 格时
         * % 的操作数仍为正 */
        if (g_app.sel == 0) s_timer_mode = 1 + ((s_timer_mode - 1 + (int)d + 4 * 8) % 4);    /* 1..4 */
        /* minutes: 1 min steps below 60, then 5 min steps; range 1..600
         * 分钟：60 以下每步 1 分钟，之后每步 5 分钟；范围 1..600 */
        else if (g_app.sel == 1) s_timer_min = AB_CLAMP(s_timer_min + (int)d * (s_timer_min >= 60 ? 5 : 1), 1, 600);
        else {
            /* alarm time in 5 min steps as minutes of the day, wrapping
             * around midnight (the double % handles negative values).
             * A running daily alarm picks up the new time by itself
             * (alarm_sync() in vibtimer.c).
             * 闹钟时间以一天中的分钟数表示，每步 5 分钟，跨午夜回绕（两次 % 处理负值）。
             * 正在运行的每日闹钟会自行采用新时间（vibtimer.c 中的 alarm_sync()）。 */
            int m = g_set.alarm_hour * 60 + g_set.alarm_min + (int)d * 5;
            m = (m % 1440 + 1440) % 1440;
            g_set.alarm_hour = (uint8_t)(m / 60); g_set.alarm_min = (uint8_t)(m % 60);
            settings_changed();
        }
        return;
    }
    g_app.sel += d;
    list_scroll(list_count());
}
