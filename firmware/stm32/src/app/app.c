/*
 * app.c -- main application: initialisation, input handling, Bluetooth events,
 * battery / power, smartwatch status. Drawing is in ui.c, practice in practice.c.
 * app.c —— 主应用程序：初始化、输入处理、蓝牙事件、电池 / 电源、智能手表状态。
 * 绘制界面在 ui.c 中，练习功能在 practice.c 中。
 *
 * Every input path ends in app_remote(RC_xxx, arg) or in a screen-specific
 * handler, so a feature behaves the same from the device buttons, the wired
 * or Bluetooth headset button, the smartwatch, and the debug console.
 * The button map is documented in docs/user_manual.md.
 * 每条输入路径最终都进入 app_remote(RC_xxx, arg) 或某个界面专用的处理函数，因此同一功能
 * 无论来自设备按键、有线或蓝牙耳机按键、智能手表还是调试控制台，行为都相同。
 * 按键映射见 docs/user_manual.md。
 *
 * Context: everything here runs in the main loop (main() -> app_loop()),
 * except the two tiny EXTI wake-up handlers. No function may block for long:
 * the audio output FIFO lasts only ~40 ms (docs/architecture.md section 3).
 * The only deliberate blocking code is the power-off path, which runs after
 * audio has been stopped.
 * 运行上下文：除了两个很小的 EXTI 唤醒中断处理函数外，这里的一切都在主循环中运行
 * （main() -> app_loop()）。任何函数都不能长时间阻塞：音频输出 FIFO 只够约 40 ms
 * （docs/architecture.md 第 3 节）。唯一有意阻塞的代码是关机路径，它在音频停止之后才运行。
 *
 * Data flow of one input:
 *   GPIO / ADC / BT event -> click_update() (click.c) -> on_button()
 *     -> lock check -> headset map | on_player_button | on_practice_button
 *        | ui_list_button (menus) -> app_remote(RC_xxx) or a direct action.
 *   Smartwatch/phone (BLE) and console commands call app_remote() directly.
 * 一次输入的数据流：GPIO / ADC / 蓝牙事件 -> click_update()（click.c）-> on_button()
 *   -> 锁定检查 -> 耳机映射 | on_player_button | on_practice_button
 *   | ui_list_button（菜单）-> app_remote(RC_xxx) 或直接执行动作。
 *   智能手表 / 手机（BLE）和控制台命令直接调用 app_remote()。
 *
 * State lives in g_app (app.h, volatile UI/runtime state) and g_set
 * (settings.h, persisted to config.ini). Anything that changes g_set must call
 * settings_changed() so settings_autosave() writes it later.
 * 状态保存在 g_app（app.h，易失的界面 / 运行时状态）和 g_set（settings.h，持久保存到
 * config.ini）中。任何修改 g_set 的代码都必须调用 settings_changed()，
 * 这样 settings_autosave() 之后才会把它写入。
 *
 * HINT: to add a new action available everywhere, add an RC_xxx command
 *       (shared/remote_protocol.h), handle it in app_remote(), then map a
 *       button to it in on_player_button()/on_practice_button() and/or add a
 *       console command (console.c). See docs/architecture.md section 9.
 * 提示：要添加一个处处可用的新动作，先添加一个 RC_xxx 命令（shared/remote_protocol.h），
 *       在 app_remote() 中处理它，然后在 on_player_button()/on_practice_button() 中
 *       把某个按键映射到它，和/或添加一条控制台命令（console.c）。
 *       见 docs/architecture.md 第 9 节。
 */
#include "app.h"
#include "ui.h"
#include "console.h"
#include "settings.h"
#include "files.h"
#include "practice.h"
#include "vibtimer.h"
#include "click.h"
#include "audio_engine.h"
#include "recorder.h"
#include "board.h"
#include "systime.h"
#include "clock.h"
#include "debug.h"
#include "periph.h"
#include "rtc.h"
#include "i2c.h"
#include "i2s_audio.h"
#include "bt_module.h"
#include "sdcard.h"
#include "wm8960.h"
#include "oled.h"
#include "vibra.h"
#include "ff.h"
#include "subtitle.h"
#include "usb_otg.h"
#include "usb_msc.h"
#include "usb_port.h"
#include "usb_hid.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

app_t g_app;

/* ------------------------------------------------------------------ inputs */
/* Input ids. IN_PLAY..IN_ENC are GPIO buttons (index into k_btn_pins, order
 * must match); IN_HEADSET (wired, ADC) and IN_BTKEY (Bluetooth headset) are
 * virtual buttons fed by poll_headset_button() and on_bt_event().
 * HINT: k_btn_pins is sized IN_ENC + 1 and the GPIO loops run i <= IN_ENC,
 *       so a new GPIO button must be inserted before IN_ENC, with its pin
 *       at the same position in k_btn_pins.
 * 输入编号。IN_PLAY..IN_ENC 是 GPIO 按键（作为 k_btn_pins 的下标，顺序必须一致）；
 * IN_HEADSET（有线耳机，ADC）和 IN_BTKEY（蓝牙耳机）是虚拟按键，分别由
 * poll_headset_button() 和 on_bt_event() 提供输入。
 * 提示：k_btn_pins 的大小是 IN_ENC + 1，GPIO 循环条件是 i <= IN_ENC，
 *       因此新的 GPIO 按键必须插在 IN_ENC 之前，并把它的引脚放在 k_btn_pins 中相同的位置。 */
enum { IN_PLAY, IN_PREV, IN_NEXT, IN_PRACTICE, IN_MENU, IN_BT, IN_ENC, IN_HEADSET, IN_BTKEY, IN_COUNT };
/* port + HAL pin mask (GPIO_PIN_n), built from board.h "GPIOx, n" pairs
 * 端口 + HAL 引脚掩码（GPIO_PIN_n），由 board.h 中的 "GPIOx, n" 对生成 */
typedef struct { GPIO_TypeDef *port; uint16_t mask; } pin_t;
/* BTN_PIN(PIN_X): PIN_X is already expanded to "GPIOx, n" here, so the
 * two-argument forms of the board.h helpers are used.
 * BTN_PIN(PIN_X)：此处 PIN_X 已展开为 "GPIOx, n"，因此使用 board.h 辅助宏的双参数形式。 */
#define BTN_PIN(...) { AB_GPIO_PORT_(__VA_ARGS__), AB_GPIO_MASK_(__VA_ARGS__) }
static const pin_t k_btn_pins[IN_ENC + 1] = {
    BTN_PIN(PIN_BTN_PLAY), BTN_PIN(PIN_BTN_PREV), BTN_PIN(PIN_BTN_NEXT), BTN_PIN(PIN_BTN_PRACTICE),
    BTN_PIN(PIN_BTN_MENU), BTN_PIN(PIN_BTN_BT), BTN_PIN(PIN_ENC_SW),
};

/* 1 if the pin reads low (buttons, jack and charger status are active low)
 * 引脚读为低电平时返回 1（按键、耳机插孔和充电状态都是低电平有效） */
static int pin_low(GPIO_TypeDef *port, uint16_t mask)
{
    return HAL_GPIO_ReadPin(port, mask) == GPIO_PIN_RESET;
}

/* Input with pull-up (the old gpio_in(..., GPIO_PULLUP)); port clocks are on
 * since board_init().
 * 带上拉的输入（即旧的 gpio_in(..., GPIO_PULLUP)）；端口时钟在 board_init() 中已打开。 */
static void pin_input_pullup(GPIO_TypeDef *port, uint16_t mask)
{
    GPIO_InitTypeDef g = {0};
    g.Pin  = mask;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(port, &g);
}
static click_t  s_click[IN_COUNT];      /* one click detector per input / 每个输入一个点击检测器 */
static int      s_hs_pressed, s_hs_no_mic;  /* wired headset: button level, "no mic" latch / 有线耳机：按键电平、"无麦克风"锁存标志 */
static uint32_t s_hs_low_since;         /* millis() when the mic line went low, 0 = not low / 麦克风线变低时的 millis()，0 = 未变低 */
static int      s_btkey_down;           /* virtual BT headset key level / 虚拟蓝牙耳机按键电平 */
static uint32_t s_btkey_t;              /* millis() of the last BT key down report / 最近一次蓝牙按键按下报告的 millis() */
static int      s_power_hold;           /* CLICK_REPEAT count while PLAY is held / 按住 PLAY 期间的 CLICK_REPEAT 计数 */

/* Subtitles of the open file. Lives in SRAM (sub_t holds a FatFs FIL and a
 * 4 KB cue index); indexed a little at a time by sub_process() in app_loop.
 * 当前打开文件的字幕。存放在 SRAM 中（sub_t 包含一个 FatFs FIL 和 4 KB 的字幕行索引）；
 * 由 app_loop 中的 sub_process() 每次建立一小部分索引。 */
static sub_t    s_sub;
static uint8_t  s_sub_warned;           /* "too many lines" shown once per file / 每个文件只提示一次"行数过多" */

/* Gap mode state, see gap_process() */
/* 间隙模式状态，见 gap_process() */
static int      s_gap;                  /* 1 = pausing so the user can repeat / 1 = 正在停顿，让用户跟读 */
static uint32_t s_gap_until, s_gap_total, s_sub_end, s_sub_len;

/* USB drive (see "USB drive" below) */
/* U盘模式（见下文 "USB drive" 一节） */
static uint8_t  s_usb_mode;             /* 1 = the computer owns the SD card / 1 = SD 卡由电脑使用 */
static uint8_t  s_usb_hold;             /* left by eject / MENU hold: stay off until the cable is unplugged / 通过弹出 / 长按 MENU 退出：在拔掉数据线之前保持关闭 */
static uint32_t s_usb_seen_ms;          /* last time the computer had us configured / 电脑最近一次让我们处于已配置状态的时间 */
static void usb_screen_button(int in, click_event_t e);

/* ---------------------------------------------------------------- helpers */
/* Short message overlaid on the screen for 1.8 s (ui.c draws it while
 * millis() < toast_until) and echoed to the log. Text longer than the
 * toast buffer (27 chars) is cut. A new toast replaces the current one.
 * 在屏幕上叠加显示 1.8 s 的短消息（toast）（在 millis() < toast_until 期间由 ui.c 绘制），
 * 同时输出到日志。超出 toast 缓冲区（27 个字符）的文本会被截断。新的 toast 会替换当前的。 */
void app_toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_app.toast, sizeof g_app.toast, fmt, ap);
    va_end(ap);
    g_app.toast_until = millis() + 1800u;
    LOGI("ui", "%s", g_app.toast);
}

/* Vibrate with 'pattern', show 'text' as a toast and, if kind != 0, send an
 * ALERT message to the phone/watch over BLE (MSG_ALERT, remote_protocol.h).
 * value: number shown by the watch (e.g. battery %, minutes left).
 * 按 'pattern' 振动，把 'text' 显示为 toast；如果 kind != 0，还通过 BLE 向手机 / 手表发送
 * ALERT 消息（MSG_ALERT，remote_protocol.h）。
 * value：手表显示的数字（例如电池 %、剩余分钟数）。 */
void app_alert(uint8_t kind, uint8_t pattern, uint16_t value, const char *text)
{
    struct link_alert a;
    memset(&a, 0, sizeof a);
    a.kind = kind;
    a.pattern = pattern;
    a.value = value;
    strncpy(a.text, text, sizeof a.text - 1u);
    vibra_play((vib_pattern_t)pattern);
    app_toast("%s", text);
    if (kind) bt_remote_send(MSG_ALERT, &a, sizeof a);          /* kind 0 = local notice only / kind 0 = 仅本地提示 */
}

/* Remember file + position in g_set for "resume" after power-on. Only marks
 * the settings dirty; settings_autosave() writes the card later, so calling
 * this often (every 1 s while playing) costs no SD writes by itself.
 * 在 g_set 中记住文件和位置，用于开机后"继续播放"。只把设置标记为已修改；
 * settings_autosave() 之后才写卡，因此频繁调用（播放时每 1 s 一次）本身不会产生 SD 写入。 */
static void save_position(void)
{
    if (!engine_path()[0]) return;
    strncpy(g_set.last_file, engine_path(), sizeof g_set.last_file - 1u);
    g_set.last_pos_ms = engine_pos_ms();
    settings_changed();
}

/*
 * Open an audio file for playback (from the file browser, NEXT/PREV file,
 * bookmarks, resume at boot, ...).
 *   path    : full path on the SD card
 *   pos_ms  : start position (0 = beginning)
 *   autoplay: 1 = start playing at once, 0 = open paused
 * Side effects: stops practice, reopens subtitles (same base name, see
 * audio/subtitle.c), resets gap mode and A-B repeat, applies the speed
 * setting, updates the resume position.
 * 打开一个音频文件用于播放（来自文件浏览器、NEXT/PREV 切换文件、书签、开机续播等）。
 *   path    ：SD 卡上的完整路径
 *   pos_ms  ：起始位置（0 = 从头开始）
 *   autoplay：1 = 立即开始播放，0 = 打开后处于暂停状态
 * 副作用：停止练习，重新打开字幕（同名文件，见 audio/subtitle.c），复位间隙模式和
 * A-B 复读，应用速度设置，更新续播位置。
 */
void app_open_file(const char *path, uint32_t pos_ms, int autoplay)
{
    if (s_usb_mode) { app_toast("USB drive: eject first"); return; }   /* the card is the computer's / SD 卡正由电脑使用 */
    if (practice_state() != PR_IDLE) practice_stop();
    if (engine_open(path) != 0) { app_toast("Cannot play this file"); return; }
    sub_close(&s_sub);
    /* sub_open only starts the index; sub_process() in app_loop finishes it */
    /* sub_open 只开始建立索引；由 app_loop 中的 sub_process() 完成 */
    if (sub_open(&s_sub, path) == 0) LOGI("app", "subtitles found for %s", files_basename(path));
    s_gap = 0;
    s_sub_end = 0;
    s_sub_warned = 0;
    engine_set_speed((float)g_set.speed_x100 / 100.0f);
    if (pos_ms) engine_seek_ms(pos_ms);
    g_app.ab_stage = 0;
    if (autoplay) engine_play();
    save_position();
}

/* Subtitles to use for navigation/display, or 0 if turned off in settings,
 * not found, or still empty.
 * 用于导航 / 显示的字幕；如果在设置中关闭、未找到或仍为空，则返回 0。 */
struct sub_s *app_subtitles(void)
{
    return (g_set.subtitles && sub_active(&s_sub) && sub_count(&s_sub)) ? &s_sub : 0;
}

/* ------------------------------------------------------------- gap mode --
 * "Listen - pause - repeat" without touching a button (picture:
 * docs/images/gap_mode.svg). After every phrase the player pauses for
 *     pause = phrase length x gap_percent / 100 + 0.5 s
 * so there is time to repeat the phrase aloud (shadowing), then continues.
 *
 * Where does a phrase end?
 *   - with subtitles: exactly at the end time of the subtitle line;
 *   - otherwise: when the pause detector reports PH_END (300 ms of quiet
 *     after speech, practice/vad.c). That is ~300 ms late, which is fine:
 *     the speaker has just stopped anyway.
 * The countdown is drawn on the player screen. PLAY skips the rest of the
 * pause; PREV/NEXT jump and play at once.
 * 间隙模式：无需按键的"听 - 停顿 - 跟读"（示意图：docs/images/gap_mode.svg）。
 * 每个短句之后播放器停顿
 *     停顿 = 短句长度 x gap_percent / 100 + 0.5 s
 * 让用户有时间大声跟读（影子跟读，shadowing），然后继续播放。
 *
 * 短句在哪里结束？
 *   - 有字幕时：正好在字幕行的结束时间；
 *   - 否则：在停顿检测器报告 PH_END 时（语音后 300 ms 安静，practice/vad.c）。
 *     这会晚约 300 ms，但没关系：说话人反正刚刚停下。
 * 倒计时绘制在播放界面上。PLAY 跳过剩余停顿；PREV/NEXT 跳转并立即播放。 */
int      app_gap_active(void)       { return s_gap; }
uint32_t app_gap_total_ms(void)     { return s_gap_total; }
uint32_t app_gap_remaining_ms(void)
{
    int32_t r = (int32_t)(s_gap_until - millis());
    return s_gap && r > 0 ? (uint32_t)r : 0u;
}

/* Pause playback for a time proportional to the phrase just heard.
 * Example: 3 s phrase, gap_percent 100 -> 3.5 s pause. Clamped to 1..20 s.
 * 按刚听到的短句长度成比例地暂停播放。
 * 例如：3 s 的短句，gap_percent 100 -> 停顿 3.5 s。限制在 1..20 s。 */
static void gap_start(uint32_t phrase_ms, uint32_t now)
{
    uint32_t pause = phrase_ms * g_set.gap_percent / 100u + 500u;
    pause = pause < 1000u ? 1000u : pause > 20000u ? 20000u : pause;
    engine_pause();
    s_gap = 1;
    s_gap_total = pause;
    s_gap_until = now + pause;
    vibra_play(VIB_TICK);                                   /* "your turn" for the pocket / 设备在口袋里时用振动提示"轮到你了" */
}

/* Called every main-loop pass. Two states:
 *   s_gap = 1 : waiting; resume when the pause has elapsed (or give up if
 *               the user stopped, started practice or recording).
 *   s_gap = 0 : playing; watch for the end of a phrase and call gap_start().
 * 每次主循环都会调用。两种状态：
 *   s_gap = 1：等待中；停顿时间到后继续播放（如果用户停止播放、开始练习或录音则放弃）。
 *   s_gap = 0：播放中；监视短句结束并调用 gap_start()。 */
static void gap_process(uint32_t now)
{
    if (s_gap) {
        /* stop waiting if something else took over */
        /* 如果其他功能接管了，就停止等待 */
        if (!g_set.gap_mode || practice_state() != PR_IDLE || rec_active() ||
            engine_state() == ENG_STOPPED || engine_state() == ENG_ENDED) { s_gap = 0; return; }
        if ((int32_t)(now - s_gap_until) >= 0) { s_gap = 0; engine_play(); }
        return;
    }
    if (!g_set.gap_mode || practice_state() != PR_IDLE || rec_active() || engine_state() != ENG_PLAYING) return;

    uint32_t pos = engine_pos_ms(), a, b, ms;
    struct sub_s *subs = app_subtitles();
    if (subs) {
        /* Remember the end of the line being played; pause when it is reached.
         * sub_cue_at() looks 300 ms ahead, so near the end of a line it may
         * already return the *next* line when two lines touch. Only accept a
         * line that has really started (a <= pos), or the pause after the
         * current line would be skipped.
         * 记住正在播放的字幕行的结束时间；到达时停顿。sub_cue_at() 会向前看 300 ms，
         * 因此当两行首尾相接时，在一行快结束时它可能已经返回*下一*行。只接受真正已经开始的行
         * （a <= pos），否则当前行之后的停顿会被跳过。 */
        if (sub_cue_at(subs, pos, &a, &b) && a <= pos && b != s_sub_end && pos < b) { s_sub_end = b; s_sub_len = b - a; }
        if (s_sub_end && pos >= s_sub_end) { s_sub_end = 0; gap_start(s_sub_len, now); }
        return;
    }
    /* No subtitles: use the live pause detector. ms = position of the phrase
     * end; the phrase start is the last detected start before it (100 ms
     * margin). If none is known, assume the phrase was 2 s long.
     * 没有字幕：使用实时停顿检测器。ms = 短句结束位置；短句起点是在它之前检测到的最后一个
     * 起点（留 100 ms 余量）。如果不知道起点，就假定短句长 2 s。 */
    if (engine_phrase_event(&ms) == PH_END) {
        uint32_t start = 0;
        if (!engine_phrase_start_before(ms > 100u ? ms - 100u : 0u, &start) || start >= ms) start = ms > 2000u ? ms - 2000u : 0u;
        gap_start(ms - start, now);
    }
}

static void set_gap_mode(int on)
{
    uint32_t stale;
    g_set.gap_mode = (uint8_t)(on != 0);
    settings_changed();
    s_gap = 0;
    s_sub_end = 0;
    (void)engine_phrase_event(&stale);                      /* an old PH_END must not pause at once / 旧的 PH_END 不能导致立即停顿 */
    app_toast(on ? "Gap mode: pause to repeat" : "Gap mode off");
}

/* Open the next (dir = +1) or previous (-1) audio file of the current folder
 * listing, or a random one in shuffle mode, and start playing it.
 * Wraps around in REPEAT_ALL mode, or when the current file is not in the
 * listing (i < 0, e.g. the browser shows another folder).
 * 打开当前文件夹列表中的下一个（dir = +1）或上一个（-1）音频文件，随机模式下打开随机文件，
 * 并开始播放。在 REPEAT_ALL 模式下，或当前文件不在列表中时（i < 0，例如浏览器显示的是
 * 另一个文件夹），会循环回绕。 */
static void open_neighbour(int dir)
{
    int i = files_index_of(engine_path());
    int wrap = g_set.repeat_mode == REPEAT_ALL;
    int j = g_set.repeat_mode == REPEAT_SHUFFLE ? files_random_audio() : files_next_audio(i, dir, wrap || i < 0);
    char p[128];
    if (j < 0 || files_path((uint32_t)j, p, sizeof p) != 0) { app_toast(dir > 0 ? "Last file" : "First file"); return; }
    app_open_file(p, 0, 1);
    app_toast("%s", files_get((uint32_t)j)->show);
}

/* Speed in percent (100 = normal). The time-stretch range is 0.5x..2.0x,
 * so the value is clamped to 50..200. Pitch is unchanged (WSOLA).
 * 速度百分比（100 = 正常）。变速不变调的范围是 0.5x..2.0x，因此数值限制在 50..200。
 * 音高不变（WSOLA）。 */
static void set_speed(int x100)
{
    x100 = x100 < 50 ? 50 : x100 > 200 ? 200 : x100;
    g_set.speed_x100 = (uint16_t)x100;
    engine_set_speed((float)x100 / 100.0f);
    settings_changed();
    app_toast("Speed %d.%02dx", x100 / 100, x100 % 100);
}

static void set_volume(int pct)
{
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    g_set.volume = (uint8_t)pct;
    engine_set_volume((uint32_t)pct);
    settings_changed();
    app_toast("Volume %d%%", pct);
}

/* Append "path,pos_ms,YYYY-MM-DD HH:MM" to the bookmarks file (AB_BOOKMARKS).
 * The SD write blocks for a few ms; acceptable for a rare user action.
 * The Bookmarks screen (ui.c) reads the same format back.
 * 把 "path,pos_ms,YYYY-MM-DD HH:MM" 追加到书签文件（AB_BOOKMARKS）。
 * SD 写入会阻塞几 ms；对很少发生的用户操作来说可以接受。
 * 书签界面（ui.c）按同样的格式读回。 */
static void add_bookmark(void)
{
    FIL f;
    rtc_time_t t;
    if (!engine_path()[0]) return;
    rtc_get(&t);
    if (f_open(&f, AB_BOOKMARKS, FA_WRITE | FA_OPEN_APPEND) != FR_OK) { app_toast("Card error"); return; }
    uint32_t ms = engine_pos_ms();
    f_printf(&f, "%s,%lu,%04u-%02u-%02u %02u:%02u\n", engine_path(), (unsigned long)ms, t.year, t.month, t.day, t.hour, t.min);
    f_close(&f);
    vibra_play(VIB_SHORT);
    app_toast("Bookmark %lu:%02lu", (unsigned long)(ms / 60000u), (unsigned long)(ms / 1000u % 60u));
}

/* A-B repeat, one button, three presses:
 *   stage 0 -> 1 : mark A at the current position
 *   stage 1 -> 2 : mark B (only if at least 300 ms after A) and loop A..B
 *   otherwise    : clear the loop (also when B would be too close to A)
 * A-B 复读，一个按键，按三次：
 *   阶段 0 -> 1：在当前位置标记 A
 *   阶段 1 -> 2：标记 B（仅当距 A 至少 300 ms）并循环 A..B
 *   其他情况   ：清除循环（B 离 A 太近时也一样） */
static void ab_repeat(void)
{
    uint32_t pos = engine_pos_ms();
    if (g_app.ab_stage == 0) { g_app.ab_a = pos; g_app.ab_stage = 1; app_toast("A set - press again for B"); }
    else if (g_app.ab_stage == 1 && pos > g_app.ab_a + 300u) {
        engine_set_loop(g_app.ab_a, pos); g_app.ab_stage = 2; engine_seek_ms(g_app.ab_a); app_toast("Repeating A-B");
    } else { engine_clear_loop(); g_app.ab_stage = 0; app_toast("A-B off"); }
}

/*
 * Start or stop a voice memo (mic -> WAV on the SD card).
 * Start: pause playback, switch a Bluetooth headset to HFP (its mic only
 * works in voice mode), set the engine to voice mode (16 kHz), record to
 * AB_REC_DIR/MMDD_HHMMSS.WAV for at most 1 hour, show SCR_RECORD.
 * Stop: only when on SCR_RECORD; restores music mode and the player screen.
 * Not available during practice (the recorder is busy there).
 * 开始或停止语音备忘录（麦克风 -> SD 卡上的 WAV）。
 * 开始：暂停播放，把蓝牙耳机切换到 HFP（耳机麦克风只在语音模式下工作），把音频引擎设为
 * 语音模式（16 kHz），录音到 AB_REC_DIR/MMDD_HHMMSS.WAV，最长 1 小时，显示 SCR_RECORD。
 * 停止：仅在 SCR_RECORD 界面上；恢复音乐模式和播放界面。
 * 练习期间不可用（录音器在练习中被占用）。
 */
static void voice_memo_toggle(void)
{
    static char path[48];                   /* static: needed again at stop / static：停止时还要用到 */
    if (rec_active() && g_app.screen == SCR_RECORD) {
        rec_stop();
        engine_set_voice_mode(0);
        g_app.screen = SCR_PLAYER;
        app_toast("Saved %s", files_basename(path));
        return;
    }
    if (practice_state() != PR_IDLE) return;
    rtc_time_t t;
    rtc_get(&t);
    f_mkdir(AB_REC_DIR);
    /* MMDD_HHMMSS.WAV: seconds included, so two memos started in the same
     * minute no longer overwrite each other (long names are enabled in FatFs)
     * MMDD_HHMMSS.WAV：包含秒，因此在同一分钟内开始的两条备忘录不会再互相覆盖
     * （FatFs 中已启用长文件名） */
    snprintf(path, sizeof path, AB_REC_DIR "/%02u%02u_%02u%02u%02u.WAV", t.month, t.day, t.hour, t.min, t.sec);
    engine_pause();
    if (engine_route() == ROUTE_BT) app_bt_set_mode(LINK_MODE_HFP);
    engine_set_voice_mode(1);
    if (rec_start(path, 0, 60u * 60u * 1000u, 0, 0) != 0) {
        /* file could not be created (card full, write-protected, removed):
         * a memo without a file is useless, so undo and tell the user
         * 无法创建文件（卡满、写保护、被拔出）：没有文件的备忘录毫无用处，
         * 因此撤销操作并告知用户 */
        rec_stop();
        engine_set_voice_mode(0);
        app_toast("Cannot create file");
        return;
    }
    g_app.screen = SCR_RECORD;
}

/* ------------------------------------------------------- central actions */
/*
 * The one entry point for user actions, whatever their source: buttons,
 * headset keys, smartwatch/phone (BT_EVT_REMOTE_CMD), console.
 *   cmd : RC_xxx (shared/remote_protocol.h)
 *   arg : command argument (speed x100, volume %, minutes, seconds, ...)
 * The meaning of PLAY/STOP/NEXT/PREV depends on the current mode
 * (practice, recording, gap pause, normal playback). Main loop only.
 * Also counts as user activity for the auto-off timer.
 *
 * HINT: new remote command = new case here. Keep the handler short (no
 *       blocking SD work); a watch can send commands in quick bursts.
 * 用户操作的唯一入口，无论来源：按键、耳机按键、智能手表 / 手机（BT_EVT_REMOTE_CMD）、
 * 控制台。
 *   cmd：RC_xxx（shared/remote_protocol.h）
 *   arg：命令参数（速度 x100、音量 %、分钟、秒等）
 * PLAY/STOP/NEXT/PREV 的含义取决于当前模式（练习、录音、间隙停顿、普通播放）。
 * 只能在主循环中调用。同时也算作用户活动，用于自动关机计时器。
 *
 * 提示：新的遥控命令 = 在这里新增一个 case。处理函数要短（不要做阻塞的 SD 操作）；
 *       手表可能会快速连续发送多条命令。
 */
void app_remote(uint8_t cmd, int16_t arg)
{
    g_app.last_input_ms = millis();
    /* USB drive mode: only commands that do not touch the card */
    /* U盘模式：只允许不访问 SD 卡的命令 */
    if (s_usb_mode && cmd != RC_VIB_TIMER && cmd != RC_VOLUME_SET && cmd != RC_SPEED_SET &&
        cmd != RC_SPEED_UP && cmd != RC_SPEED_DOWN) {
        app_toast("USB drive: eject first");
        return;
    }
    int practising = practice_state() != PR_IDLE;
    uint32_t p;

    switch (cmd) {
    case RC_PLAY_PAUSE:
        if (practising) {
            if (practice_state() == PR_LISTEN) engine_pause();          /* skip to "your turn" / 跳到"轮到你了" */
            else if (practice_state() == PR_RESULT) practice_retry();
            break;
        }
        if (rec_active()) { voice_memo_toggle(); break; }
        if (s_gap) { s_gap = 0; engine_play(); break; }      /* skip the rest of the gap / 跳过剩余的停顿 */
        if (!engine_path()[0]) {                     /* nothing open yet: play the first file / 还没有打开任何文件：播放第一个文件 */
            int i = files_first_audio();
            char path[128];
            if (i < 0 || files_path((uint32_t)i, path, sizeof path)) { app_toast("No audio files"); break; }
            app_open_file(path, 0, 1);
            break;
        }
        engine_toggle();
        save_position();
        break;
    case RC_STOP:
        if (practising) { practice_stop(); app_toast("Practice ended"); break; }
        if (rec_active()) { voice_memo_toggle(); break; }
        engine_stop();
        vibra_play(VIB_DOUBLE);
        app_toast("Stopped");
        save_position();
        break;
    case RC_NEXT: {
        if (practising) { practice_next_phrase(); break; }
        /* sentence by sentence: subtitle lines if there are any, else the
         * phrases found by the pause detector, else skip_s seconds
         * 逐句跳转：有字幕时按字幕行，否则按停顿检测器找到的短句，再否则跳 skip_s 秒 */
        uint32_t a, b, pos = engine_pos_ms();
        struct sub_s *subs = app_subtitles();
        /* seek 120 ms before the cue so its first syllable is not clipped;
         * +300 ms skips the phrase that is starting right now
         * 跳到字幕行之前 120 ms，避免第一个音节被截掉；
         * +300 ms 用于跳过正在开始的这个短句 */
        if (subs && sub_next_cue(subs, pos, &a, &b)) engine_seek_ms(a > 120u ? a - 120u : 0u);
        else if (engine_phrase_start_after(pos + 300u, &p)) engine_seek_ms(p);
        else engine_seek_rel((int32_t)g_set.skip_s * 1000);
        if (s_gap) { s_gap = 0; engine_play(); }
        s_sub_end = 0;
        break;
    }
    case RC_PREV: {
        if (practising) { practice_prev_phrase(); break; }
        /* like a CD player: the start of this line, or the previous one when
         * pressed again within 1.5 s
         * 像 CD 播放器一样：回到本行开头；如果在 1.5 s 内再次按下，则回到上一行 */
        uint32_t a, b, pos = engine_pos_ms();
        struct sub_s *subs = app_subtitles();
        if (subs && sub_prev_cue(subs, pos > 1500u ? pos - 1500u : 0u, &a, &b)) engine_seek_ms(a > 120u ? a - 120u : 0u);
        /* >1.5 s into the phrase: back to its start; else the phrase before
         * (search from 1.9 s back so the current start is skipped)
         * 已进入短句超过 1.5 s：回到它的开头；否则回到前一个短句
         * （从 1.9 s 之前开始搜索，从而跳过当前短句的起点） */
        else if (engine_phrase_start_before(pos, &p) && pos - p > 1500u) engine_seek_ms(p);
        else if (pos > 1900u && engine_phrase_start_before(pos - 1900u, &p)) engine_seek_ms(p);
        else engine_seek_rel(-(int32_t)g_set.skip_s * 1000);
        if (s_gap) { s_gap = 0; engine_play(); }
        s_sub_end = 0;
        break;
    }
    case RC_SPEED_SET:   set_speed(arg); break;
    case RC_SPEED_UP:    set_speed(g_set.speed_x100 + g_set.speed_step); break;
    case RC_SPEED_DOWN:  set_speed(g_set.speed_x100 - g_set.speed_step); break;
    case RC_VOLUME_SET:  set_volume(arg); break;
    case RC_AB_REPEAT:   ab_repeat(); break;
    case RC_PRACTICE:    if (practising) practice_stop(); else practice_start(); break;
    case RC_RECORD:      voice_memo_toggle(); break;
    case RC_VIB_TIMER:
        /* arg = minutes; keeps the last timer kind (alarm excluded, it has
         * no minutes), default interval
         * arg = 分钟数；沿用上次的计时器类型（闹钟除外，它没有分钟数），默认为间隔模式 */
        if (arg <= 0) { vt_stop(); app_toast("Timer off"); }
        else { vt_start(g_set.vib_mode && g_set.vib_mode != VT_ALARM ? (vt_mode_t)g_set.vib_mode : VT_INTERVAL, (uint16_t)arg); app_toast("Timer %d min", arg); }
        break;
    case RC_SEEK_REL:    engine_seek_rel((int32_t)arg * 1000); break;
    case RC_REPLAY_ERROR: if (practising) practice_replay_next_error(); break;
    case RC_BOOKMARK:    add_bookmark(); break;
    /* arg 0 = off, 1 = on, anything else = toggle */
    /* arg 0 = 关，1 = 开，其他值 = 切换 */
    case RC_GAP_MODE:    set_gap_mode(arg == 0 ? 0 : arg == 1 ? 1 : !g_set.gap_mode); break;
    case RC_REVIEW:      if (practising) practice_stop(); ui_review_open(1); break;
    case RC_PITCH_VIEW:  if (practising) practice_toggle_view(); break;
    default: break;
    }
}

/* Switch the Bluetooth headset link between A2DP (music, no mic) and HFP
 * (voice, mic on, lower quality). If audio goes to Bluetooth, the engine is
 * re-routed too (HFP -> 16 kHz voice path, see docs/architecture.md 4).
 * 在 A2DP（音乐，无麦克风）和 HFP（语音，麦克风开启，音质较低）之间切换蓝牙耳机链路。
 * 如果音频正输出到蓝牙，音频引擎也会重新路由（HFP -> 16 kHz 语音通路，
 * 见 docs/architecture.md 第 4 节）。 */
void app_bt_set_mode(uint8_t mode)
{
    bt_set_mode(mode);
    g_app.bt_mode = mode;
    if (engine_route() == ROUTE_BT) engine_set_route(ROUTE_BT, mode == LINK_MODE_HFP);
}

/* ------------------------------------------------------ button handling */
/* Button map on the player screen (docs/user_manual.md has the user view).
 * HINT: keep docs/user_manual.md in sync when you change a mapping.
 * 播放界面上的按键映射（docs/user_manual.md 中有面向用户的说明）。
 * 提示：修改映射时要同步更新 docs/user_manual.md。 */
static void on_player_button(int in, click_event_t e)
{
    switch (in) {
    case IN_PLAY:
        if (e == CLICK_SINGLE) app_remote(RC_PLAY_PAUSE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_STOP, 0);
        else if (e == CLICK_TRIPLE) app_remote(RC_PRACTICE, 0);
        else if (e == CLICK_LONG) { s_power_hold = 0; app_toast("Hold to power off..."); }
        /* long_ms + 9 x repeat_ms (150 ms) = ~2 s total hold with default
         * settings -> power off
         * long_ms + 9 x repeat_ms（150 ms）= 默认设置下总共按住约 2 s -> 关机 */
        else if (e == CLICK_REPEAT && ++s_power_hold == 9) app_power_off();
        break;
    case IN_PREV:
        if (e == CLICK_SINGLE) app_remote(RC_PREV, 0);
        else if (e == CLICK_DOUBLE) open_neighbour(-1);
        else if (e == CLICK_LONG || e == CLICK_REPEAT) engine_seek_rel(-(int32_t)g_set.skip_s * 1000);
        break;
    case IN_NEXT:
        if (e == CLICK_SINGLE) app_remote(RC_NEXT, 0);
        else if (e == CLICK_DOUBLE) open_neighbour(+1);
        else if (e == CLICK_LONG || e == CLICK_REPEAT) engine_seek_rel((int32_t)g_set.skip_s * 1000);
        break;
    case IN_PRACTICE:
        if (e == CLICK_SINGLE) app_remote(RC_PRACTICE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_AB_REPEAT, 0);
        else if (e == CLICK_LONG) app_remote(RC_RECORD, 0);
        break;
    case IN_MENU:
        if (e == CLICK_SINGLE) { g_app.screen = SCR_MENU; g_app.sel = 0; g_app.top = 0; }
        else if (e == CLICK_DOUBLE) app_remote(RC_BOOKMARK, 0);
        break;
    case IN_BT:
        if (e == CLICK_SINGLE) { bt_connect_last(); g_app.screen = SCR_BT; app_toast("Connecting..."); }
        else if (e == CLICK_DOUBLE) {
            uint8_t m = g_app.bt_mode == LINK_MODE_HFP ? LINK_MODE_A2DP : LINK_MODE_HFP;
            app_bt_set_mode(m);
            app_toast(m == LINK_MODE_HFP ? "BT: voice (mic on)" : "BT: music quality");
        } else if (e == CLICK_LONG) { bt_pair(); g_app.screen = SCR_BT; app_toast("Pairing: put headset in pair mode"); }
        break;
    case IN_ENC:
        if (e == CLICK_SINGLE) { g_app.knob = g_app.knob == KNOB_SPEED ? KNOB_VOLUME : KNOB_SPEED; app_toast(g_app.knob == KNOB_SPEED ? "Knob: speed" : "Knob: volume"); }
        else if (e == CLICK_DOUBLE) set_speed(100);
        else if (e == CLICK_TRIPLE) set_gap_mode(!g_set.gap_mode);
        break;
    default: break;
    }
}

/* Button map on the practice screen (practice.c state machine). */
/* 练习界面上的按键映射（practice.c 状态机）。 */
static void on_practice_button(int in, click_event_t e)
{
    switch (in) {
    case IN_PLAY:
        if (e == CLICK_SINGLE) app_remote(RC_PLAY_PAUSE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_STOP, 0);
        break;
    case IN_NEXT:     if (e == CLICK_SINGLE) practice_next_phrase(); break;
    case IN_PREV:
        if (e == CLICK_SINGLE) practice_replay_ref();
        else if (e == CLICK_DOUBLE) practice_prev_phrase();
        break;
    case IN_PRACTICE:
        if (e == CLICK_SINGLE) practice_replay_next_error();
        else if (e == CLICK_DOUBLE) practice_listen_self();
        else if (e == CLICK_LONG) app_remote(RC_STOP, 0);
        break;
    case IN_ENC:      if (e == CLICK_SINGLE) practice_replay_segment(); break;
    case IN_MENU:
        /* on the result: switch words <-> melody view; otherwise leave practice */
        /* 在结果界面：在单词视图和语调（旋律）视图之间切换；否则退出练习 */
        if (e == CLICK_SINGLE) { if (practice_state() == PR_RESULT) practice_toggle_view(); else app_remote(RC_STOP, 0); }
        else if (e == CLICK_LONG) app_remote(RC_STOP, 0);
        break;
    default: break;
    }
}

/*
 * Dispatch one click event of input 'in'. Order of checks:
 *   1. ignore NONE/PRESS/LONG_RELEASE (no action is bound to them)
 *   2. long press on the knob toggles the button lock (works while locked)
 *   3. locked -> only a toast
 *   4. headset keys -> fixed simple map, independent of the screen
 *   5. per screen: practice, player, record, or a list/menu screen (ui.c)
 * 分发输入 'in' 的一个点击事件。检查顺序：
 *   1. 忽略 NONE/PRESS/LONG_RELEASE（它们没有绑定任何动作）
 *   2. 长按旋钮切换按键锁（锁定时也有效）
 *   3. 已锁定 -> 只显示一个 toast 提示
 *   4. 耳机按键 -> 固定的简单映射，与当前界面无关
 *   5. 按界面分发：练习、播放、录音，或列表 / 菜单界面（ui.c）
 */
static void on_button(int in, click_event_t e)
{
    if (e == CLICK_NONE || e == CLICK_PRESS || e == CLICK_LONG_RELEASE) return;
    g_app.last_input_ms = millis();
    if (in == IN_ENC && e == CLICK_LONG) {
        g_app.locked = !g_app.locked;
        vibra_play(VIB_SHORT);
        app_toast(g_app.locked ? "Buttons locked" : "Unlocked");
        return;
    }
    if (g_app.locked) { app_toast("Locked: hold knob to unlock"); return; }
    if (e != CLICK_REPEAT) vibra_play(VIB_TICK);           /* haptic feedback, not on auto-repeat / 触觉反馈，自动重复时不振动 */
    if (g_app.screen == SCR_USB) { usb_screen_button(in, e); return; }

    /* headset buttons (wired or Bluetooth) always use the same simple map */
    /* 耳机按键（有线或蓝牙）始终使用同一套简单映射 */
    if (in == IN_HEADSET || in == IN_BTKEY) {
        if (e == CLICK_SINGLE) app_remote(RC_PLAY_PAUSE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_STOP, 0);
        else if (e == CLICK_TRIPLE) app_remote(RC_PRACTICE, 0);
        else if (e == CLICK_LONG) app_remote(practice_state() != PR_IDLE ? RC_REPLAY_ERROR : RC_NEXT, 0);
        return;
    }
    if (g_app.screen == SCR_PRACTICE) on_practice_button(in, e);
    else if (g_app.screen == SCR_PLAYER) on_player_button(in, e);
    else if (g_app.screen == SCR_RECORD) { if (in == IN_PLAY || in == IN_MENU || in == IN_PRACTICE) voice_memo_toggle(); }
    /* menus/lists: PLAY or knob = OK, MENU = back, NEXT/PREV = down/up,
     * PRACTICE = alternate action (screen-specific, see ui.c)
     * 菜单 / 列表：PLAY 或旋钮 = 确定，MENU = 返回，NEXT/PREV = 下 / 上，
     * PRACTICE = 备用动作（因界面而异，见 ui.c） */
    else ui_list_button(in == IN_PLAY || in == IN_ENC ? UI_KEY_OK : in == IN_MENU ? UI_KEY_BACK :
                        in == IN_NEXT ? UI_KEY_DOWN : in == IN_PREV ? UI_KEY_UP :
                        in == IN_PRACTICE ? UI_KEY_ALT : UI_KEY_NONE, e);
}

/* Rotary knob: d = detents turned since the last poll (+ clockwise, as
 * reported by encoder_delta()). Speed in speed_step units, volume in 5 %.
 * 旋钮：d = 自上次轮询以来转过的格数（顺时针为 +，由 encoder_delta() 报告）。
 * 速度以 speed_step 为单位调节，音量以 5 % 为单位调节。 */
static void on_encoder(int32_t d)
{
    if (!d) return;
    g_app.last_input_ms = millis();
    if (g_app.locked) return;
    if (g_app.screen == SCR_PLAYER) {
        if (g_app.knob == KNOB_SPEED) set_speed(g_set.speed_x100 + d * g_set.speed_step);
        else set_volume(g_set.volume + d * 5);
    } else if (g_app.screen == SCR_PRACTICE) {
        if (practice_state() == PR_RESULT) practice_select(d > 0 ? 1 : -1);
        else set_speed(g_set.speed_x100 + d * g_set.speed_step);       /* slow the reference down / 放慢参考音频 */
    } else {
        ui_list_encoder(d);
    }
}

/* ------------------------------------------- USB keyboard and mouse */
/*
 * A USB keyboard or mouse on an OTG adapter (drv/usb_port.c, usb_hid.c)
 * controls the player like the buttons and the knob do. Keys and mouse
 * buttons that stand for a device button run through their own click
 * detector, so click / double click / hold mean the same as on the device
 * (double click = stop, hold = power off / seek / record ...):
 *
 *   Space, Enter*, left mouse          PLAY      play/pause, double = stop
 *   Left / Right arrow*, mouse 4 / 5   PREV/NEXT phrase, hold = rewind / forward
 *   P, middle mouse                    PRACTICE  double = A-B, hold = record
 *   Esc*, Backspace*, M, right mouse   MENU      menu, double = bookmark
 *   B                                  BT        connect, hold = pair
 *   Tab                                knob push speed/volume knob; hold = lock
 *
 * Direct keys (act at once, repeat while held):
 *   Up / Down        speed +/- (player), move (menus), choose (practice result)
 *   mouse wheel      the knob: speed or volume (player), move / change (menus)
 *   + / -            volume (also the keypad keys)
 *   [ / ]            speed -/+          1  normal speed (1.00x)
 *   Shift+Left/Right rewind / forward skip_s seconds
 *   PageUp/PageDown  previous / next file      Home  back to the start
 *   S stop  R record  A A-B repeat  K bookmark  G gap mode
 * (*) in menus and lists: Enter = OK, Esc / Backspace = back, Left / Right
 *     = the knob (change a setting's value), so they act at once.
 * Full table with pictures: docs/usb_keyboard.md section 7.
 *
 * 通过 OTG 转接头连接的 USB 键盘或鼠标（drv/usb_port.c、usb_hid.c）可以像按键和旋钮
 * 一样控制播放器。代表某个设备按键的键盘按键和鼠标按键会经过各自的点击检测器，因此单击 /
 * 双击（double click）/ 长按的含义与设备上相同（双击 = 停止，长按 = 关机 / 快进快退 /
 * 录音……）。上表左列是键盘 / 鼠标按键，中列是对应的设备按键，右列是功能：
 *   Space、Enter*、鼠标左键            -> PLAY：播放/暂停，双击 = 停止
 *   左 / 右方向键*、鼠标键 4 / 5       -> PREV/NEXT：上 / 下一个短句，长按 = 快退 / 快进
 *   P、鼠标中键                        -> PRACTICE：双击 = A-B，长按 = 录音
 *   Esc*、Backspace*、M、鼠标右键      -> MENU：菜单，双击 = 书签
 *   B                                  -> BT：连接，长按 = 配对
 *   Tab                                -> 按下旋钮：切换速度/音量旋钮；长按 = 锁定
 * 直接按键（立即生效，按住时重复）：
 *   上 / 下方向键：速度 +/-（播放界面）、移动（菜单）、选择（练习结果）
 *   鼠标滚轮：相当于旋钮：速度或音量（播放界面）、移动 / 修改（菜单）
 *   + / -：音量（小键盘按键也可以）
 *   [ / ]：速度 -/+；1：正常速度（1.00x）
 *   Shift+左/右：快退 / 快进 skip_s 秒
 *   PageUp/PageDown：上一个 / 下一个文件；Home：回到开头
 *   S 停止，R 录音，A A-B 复读，K 书签，G 间隙模式
 * (*) 在菜单和列表中：Enter = 确定，Esc / Backspace = 返回，左 / 右 = 旋钮（修改设置值），
 *     因此它们会立即生效。
 * 带图的完整表格：docs/usb_keyboard.md 第 7 节。
 */
enum { HB_PLAY, HB_PREV, HB_NEXT, HB_PRACTICE, HB_MENU, HB_BT, HB_ENC, HB_COUNT };
static const uint8_t k_hb_in[HB_COUNT] = { IN_PLAY, IN_PREV, IN_NEXT, IN_PRACTICE, IN_MENU, IN_BT, IN_ENC };
static click_t  s_hid_click[HB_COUNT];
static uint8_t  s_hb_held[HB_COUNT];        /* keys / mouse buttons holding each virtual button / 按住每个虚拟按键的键盘键 / 鼠标键数量 */
static struct { uint8_t code, hb; } s_hheld[8];     /* which key (0x80 | n = mouse button n) holds which / 哪个键（0x80 | n = 鼠标键 n）按住了哪个虚拟按键 */
static hid_state_t s_hid_last;
static void apply_click_timing(void);
static usbp_role_t s_port_last;

static void hid_clicks_init(void)
{
    for (int i = 0; i < HB_COUNT; i++)
        click_init(&s_hid_click[i], i == HB_PREV || i == HB_NEXT || i == HB_MENU || i == HB_BT || i == HB_ENC ? 2 : 3);
    for (unsigned i = 0; i < sizeof s_hheld / sizeof s_hheld[0]; i++) s_hheld[i].code = 0;
    for (int i = 0; i < HB_COUNT; i++) s_hb_held[i] = 0;
}

static void hb_press(uint8_t code, int hb)
{
    for (unsigned i = 0; i < sizeof s_hheld / sizeof s_hheld[0]; i++) {
        if (!s_hheld[i].code) { s_hheld[i].code = code; s_hheld[i].hb = (uint8_t)hb; s_hb_held[hb]++; return; }
    }
}

static void hb_release(uint8_t code)
{
    for (unsigned i = 0; i < sizeof s_hheld / sizeof s_hheld[0]; i++) {
        if (s_hheld[i].code == code) {
            if (s_hb_held[s_hheld[i].hb]) s_hb_held[s_hheld[i].hb]--;
            s_hheld[i].code = 0;
        }
    }
}

/* menus and lists: everything except the player-like screens */
/* 菜单和列表：除播放类界面以外的所有界面 */
static int screen_is_list(void)
{
    return g_app.screen != SCR_PLAYER && g_app.screen != SCR_PRACTICE && g_app.screen != SCR_RECORD && g_app.screen != SCR_USB;
}

static void hid_key(uint8_t c, uint8_t mods, int repeat)
{
    int list = screen_is_list();
    int shift = (mods & HID_MOD_SHIFT) != 0;
    int hb = -1;
    /* keys that are a device button */
    /* 代表某个设备按键的键 */
    switch (c) {
    case HID_KEY_SPACE:                                         hb = HB_PLAY; break;
    case HID_KEY_ENTER: case HID_KEY_KP_ENTER:                  hb = list ? -1 : HB_PLAY; break;
    case HID_KEY_LEFT:                                          hb = list || shift ? -1 : HB_PREV; break;
    case HID_KEY_RIGHT:                                         hb = list || shift ? -1 : HB_NEXT; break;
    case HID_KEY_ESC: case HID_KEY_BACKSPACE:                   hb = list ? -1 : HB_MENU; break;
    case HID_KEY_LETTER('m'):                                   hb = HB_MENU; break;
    case HID_KEY_LETTER('p'):                                   hb = HB_PRACTICE; break;
    case HID_KEY_LETTER('b'):                                   hb = HB_BT; break;
    case HID_KEY_TAB:                                           hb = HB_ENC; break;
    default: break;
    }
    if (hb >= 0) { if (!repeat) hb_press(c, hb); return; }   /* the click detector handles holding / 按住由点击检测器处理 */

    /* direct keys */
    /* 直接按键 */
    g_app.last_input_ms = millis();
    if (g_app.locked) { if (!repeat) app_toast("Locked: hold Tab or the knob"); return; }
    int up = c == HID_KEY_UP;
    switch (c) {
    case HID_KEY_UP: case HID_KEY_DOWN:
        if (list) ui_list_button(up ? UI_KEY_UP : UI_KEY_DOWN, CLICK_SINGLE);
        else if (g_app.screen == SCR_PRACTICE && practice_state() == PR_RESULT) on_encoder(up ? -1 : 1);
        else if (g_app.screen == SCR_PLAYER || g_app.screen == SCR_PRACTICE) set_speed(g_set.speed_x100 + (up ? 1 : -1) * g_set.speed_step);
        break;
    case HID_KEY_LEFT: case HID_KEY_RIGHT:
        if (list) on_encoder(c == HID_KEY_LEFT ? -1 : 1);       /* like turning the knob / 相当于转动旋钮 */
        else if (g_app.screen == SCR_PLAYER) engine_seek_rel((c == HID_KEY_LEFT ? -1 : 1) * (int32_t)g_set.skip_s * 1000);
        break;
    case HID_KEY_ENTER: case HID_KEY_KP_ENTER:
        if (!repeat) ui_list_button(UI_KEY_OK, CLICK_SINGLE);
        break;
    case HID_KEY_ESC: case HID_KEY_BACKSPACE:
        if (!repeat) ui_list_button(UI_KEY_BACK, CLICK_SINGLE);
        break;
    case HID_KEY_EQUAL: case HID_KEY_KP_PLUS:   set_volume(g_set.volume + 5); break;
    case HID_KEY_MINUS: case HID_KEY_KP_MINUS:  set_volume(g_set.volume - 5); break;
    case HID_KEY_LBRACKET: set_speed(g_set.speed_x100 - g_set.speed_step); break;
    case HID_KEY_RBRACKET: set_speed(g_set.speed_x100 + g_set.speed_step); break;
    default:
        if (repeat || list) break;                              /* the rest: player screens, once / 其余按键：仅在播放类界面，只触发一次 */
        if (c == HID_KEY_1) set_speed(100);
        else if (c == HID_KEY_PAGEUP) open_neighbour(-1);
        else if (c == HID_KEY_PAGEDOWN) open_neighbour(+1);
        else if (c == HID_KEY_HOME) engine_seek_ms(0);
        else if (c == HID_KEY_LETTER('s')) app_remote(RC_STOP, 0);
        else if (c == HID_KEY_LETTER('r')) app_remote(RC_RECORD, 0);
        else if (c == HID_KEY_LETTER('a')) app_remote(RC_AB_REPEAT, 0);
        else if (c == HID_KEY_LETTER('k')) app_remote(RC_BOOKMARK, 0);
        else if (c == HID_KEY_LETTER('g')) set_gap_mode(!g_set.gap_mode);
        break;
    }
}

static void on_hid_event(const hid_event_t *e)
{
    switch (e->type) {
    case HID_EV_KEY_DOWN:   hid_key(e->code, e->mods, 0); break;
    case HID_EV_KEY_REPEAT: hid_key(e->code, e->mods, 1); break;
    case HID_EV_KEY_UP:     hb_release(e->code); break;
    case HID_EV_BTN_DOWN: {
        static const int8_t k_mouse_hb[6] = { -1, HB_PLAY, HB_MENU, HB_PRACTICE, HB_PREV, HB_NEXT };
        if (e->code <= 5u && k_mouse_hb[e->code] >= 0) hb_press((uint8_t)(0x80u | e->code), k_mouse_hb[e->code]);
        break;
    }
    case HID_EV_BTN_UP:     hb_release((uint8_t)(0x80u | e->code)); break;
    case HID_EV_WHEEL:
        /* wheel up = +1: faster / louder on the player, up the list in menus */
        /* 滚轮向上 = +1：在播放界面加快 / 增大音量，在菜单中向上移动 */
        on_encoder(screen_is_list() ? -e->value : e->value);
        break;
    default: break;
    }
}

/* Every 2 ms from poll_inputs(): connect / fail messages, events, then the
 * click detectors of the virtual buttons.
 * 由 poll_inputs() 每 2 ms 调用一次：先处理连接 / 失败提示和事件，再运行虚拟按键的点击检测器。 */
static void poll_usb_input(uint32_t now)
{
    usbp_role_t role = usb_port_role();
    if (role != s_port_last) {
        if (role == USBP_FAULT) app_toast("USB: too much current, 5 V off");
        s_port_last = role;
    }
    hid_state_t st = hid_state();
    if (st != s_hid_last) {
        if (st == HID_ST_READY)
            app_toast(hid_has_keyboard() && hid_has_mouse() ? "Keyboard + mouse ready" : hid_has_keyboard() ? "Keyboard ready" : "Mouse ready");
        else if (st == HID_ST_FAILED) app_toast("USB: %s", hid_error());
        else if (s_hid_last == HID_ST_READY) {
            app_toast("Keyboard / mouse removed");
            hid_clicks_init();                                  /* release all: no click from a vanished key / 全部释放：已消失的按键不能再产生点击 */
            apply_click_timing();
        }
        LOGI("app", "usb input: state %d kbd %d mouse %d VID:PID %04X:%04X %s", st, hid_has_keyboard(), hid_has_mouse(),
             hid_vid(), hid_pid(), hid_error());
        s_hid_last = st;
    }
    hid_event_t e;
    for (int n = 0; n < 16 && hid_get_event(&e); n++) on_hid_event(&e);
    for (int i = 0; i < HB_COUNT; i++) on_button(k_hb_in[i], click_update(&s_hid_click[i], s_hb_held[i] > 0, now));
}

/* Wired 4-pole headset: pressing the button shorts the mic line to ground. */
/* 有线四段式耳机：按下按键会把麦克风线短接到地。 */
/* Polled every 10 ms while a plug is inserted. A mic line that stays below
 * 200 mV for 5 s is not a button press but a plug without mic (3-pole) or
 * with the other pin order (OMTP): the input is then ignored until the line
 * goes high again or the plug is re-inserted.
 * 插头插入时每 10 ms 轮询一次。麦克风线持续低于 200 mV 达 5 s，说明不是按键被按下，
 * 而是没有麦克风的插头（三段式）或引脚顺序不同的插头（OMTP）：此后忽略该输入，
 * 直到线路重新变高或插头被重新插入。 */
static void poll_headset_button(uint32_t now)
{
    int pressed = 0;
    if (g_app.jack) {
        uint32_t mv = adc_read_mv(ADC_CH_HS_BTN);
        pressed = mv < 200u;                            /* mic bias pulled to ~0 V / 麦克风偏置被拉到约 0 V */
        if (pressed) { if (!s_hs_low_since) s_hs_low_since = now; }
        else { s_hs_low_since = 0; s_hs_no_mic = 0; }
        if (s_hs_low_since && now - s_hs_low_since > 5000u && !s_hs_no_mic) {
            s_hs_no_mic = 1;                                /* 3-pole headphones / OMTP: no button / 三段式耳机 / OMTP：没有按键 */
            LOGI("app", "headset mic line low for 5 s: no mic/button, ignoring");
        }
        if (s_hs_no_mic) pressed = 0;
    }
    s_hs_pressed = pressed;
    on_button(IN_HEADSET, click_update(&s_click[IN_HEADSET], s_hs_pressed, now));
}

/* Copy the user's double-click and long-press times into every click
 * detector. Bluetooth headset keys reach us as state changes reported by the
 * module (docs/bt_module.md section 6), with up to ~0.2 s of radio delay that
 * differs from press to press: their double click gets 250 ms more.
 * 把用户设置的双击和长按时间复制到每个点击检测器中。蓝牙耳机按键以模块报告的状态变化
 * 形式到达（docs/bt_module.md 第 6 节），带有每次按键都不同、最多约 0.2 s 的无线延迟：
 * 因此它们的双击时间窗多给 250 ms。 */
static uint16_t s_click_dbl_ms, s_click_long_ms;    /* values last applied / 上次应用的值 */
static void apply_click_timing(void)
{
    for (int i = 0; i < IN_COUNT; i++) {
        s_click[i].double_ms = g_set.double_click_ms;
        s_click[i].long_ms = g_set.long_press_ms;
    }
    s_click[IN_BTKEY].double_ms = (uint16_t)(g_set.double_click_ms + 250u);
    for (int i = 0; i < HB_COUNT; i++) {
        s_hid_click[i].double_ms = g_set.double_click_ms;
        s_hid_click[i].long_ms = g_set.long_press_ms;
    }
    s_click_dbl_ms = g_set.double_click_ms;
    s_click_long_ms = g_set.long_press_ms;
}

/* Called every 2 ms from app_loop(). Buttons are active low (pull-up, the
 * button connects to GND), hence the '!'. The Bluetooth key has no reliable
 * release event, so it is released automatically 150 ms after the last
 * "down" report.
 * 由 app_loop() 每 2 ms 调用一次。按键为低电平有效（上拉，按键接到 GND），因此用 '!'。
 * 蓝牙按键没有可靠的松开事件，因此在最后一次"按下"报告 150 ms 后自动视为松开。 */
static void poll_inputs(void)
{
    uint32_t now = millis();
    /* The timings can change at any time (Settings screen, console "set",
     * config edits): apply them here, so every path takes effect at once.
     * 时间参数随时可能改变（设置界面、控制台 "set"、编辑配置文件）：在这里应用，
     * 这样无论通过哪条路径修改都能立即生效。 */
    if (g_set.double_click_ms != s_click_dbl_ms || g_set.long_press_ms != s_click_long_ms) apply_click_timing();
    for (int i = 0; i <= IN_ENC; i++)
        on_button(i, click_update(&s_click[i], pin_low(k_btn_pins[i].port, k_btn_pins[i].mask), now));
    if (s_btkey_down && now - s_btkey_t > 150u) s_btkey_down = 0;    /* headset sent no release / 耳机没有发送松开 */
    on_button(IN_BTKEY, click_update(&s_click[IN_BTKEY], s_btkey_down, now));
    on_encoder(encoder_delta());
    poll_usb_input(now);
}

/* ------------------------------------------- Bluetooth module events */
static void push_watch_status(void);

/*
 * Callback given to bt_poll(): one event from the Bluetooth module driver
 * (drv/bt_module.c), already parsed. Runs in the main loop, not in the UART
 * interrupt, so it may call anything here.
 *   type : BT_EVT_xxx
 *   p,len: payload (a packed struct for STATE / REMOTE_CMD; always check len
 *          before memcpy, as done below)
 * HINT: to react to a new module event, add the BT_EVT_xxx in bt_module.h,
 *       emit it from on_line() in bt_module.c, and add a case here.
 * 传给 bt_poll() 的回调（callback）：来自蓝牙模块驱动（drv/bt_module.c）的一个已解析事件。
 * 在主循环中运行，而不是在 UART 中断中，因此可以调用这里的任何函数。
 *   type ：BT_EVT_xxx
 *   p,len：负载（STATE / REMOTE_CMD 为打包的结构体；memcpy 之前一定要检查 len，如下所示）
 * 提示：要响应新的模块事件，在 bt_module.h 中添加 BT_EVT_xxx，在 bt_module.c 的
 *       on_line() 中发出它，并在这里添加一个 case。
 */
static void on_bt_event(uint8_t type, const uint8_t *p, uint8_t len)
{
    switch (type) {
    case BT_EVT_READY:
        g_app.bt_ok = 1;
        if (g_set.bt_auto_connect && g_app.bt_conn < BT_CONNECTING) bt_connect_last();
        break;
    case BT_EVT_HELLO: {                                    /* phone app opened: send everything / 手机 App 已打开：发送全部信息 */
        uint8_t v[3] = { REMOTE_PROTOCOL_VERSION, FW_VERSION_MAJOR, FW_VERSION_MINOR };
        bt_remote_send(MSG_VERSION, v, sizeof v);
        push_watch_status();
        practice_send_last_result();
        break;
    }
    case BT_EVT_SCAN_DONE:
        if (len >= 1 && !p[0]) app_toast("No headset found");
        break;
    case BT_EVT_STATE: {
        struct link_bt_state s;
        if (len < sizeof s) break;
        memcpy(&s, p, sizeof s);
        uint8_t was = g_app.bt_conn;                        /* act only on transitions / 只在状态变化时动作 */
        g_app.bt_conn = s.conn;
        g_app.bt_codec = s.codec;
        memcpy(g_app.bt_peer, s.name, sizeof g_app.bt_peer - 1u);
        if (s.conn >= BT_CONNECTED && was < BT_CONNECTED) {
            engine_set_route(ROUTE_BT, g_app.bt_mode == LINK_MODE_HFP);
            if (g_app.bt_mode == LINK_MODE_OFF) app_bt_set_mode(LINK_MODE_A2DP);
            app_alert(0, VIB_SHORT, 0, "Headset connected");
        } else if (s.conn < BT_CONNECTED && was >= BT_CONNECTED) {
            engine_pause();                                 /* like a phone: never blast the speaker / 像手机一样：绝不突然从扬声器大声外放 */
            engine_set_route(ROUTE_WIRED, 0);
            app_alert(0, VIB_DOUBLE, 0, "Headset disconnected");
        }
        break;
    }
    case BT_EVT_AVRC_KEY:
        /* p[0] = key, p[1] = 1 pressed / 0 released. PLAY/PAUSE go through
         * the click detector (single/double/triple); other keys act at once.
         * p[0] = 按键，p[1] = 1 按下 / 0 松开。PLAY/PAUSE 经过点击检测器
         * （单击/双击/三击）；其他按键立即生效。 */
        if (len < 2) break;
        if (p[0] == AVRC_KEY_PLAY || p[0] == AVRC_KEY_PAUSE) {
            if (p[1]) { s_btkey_down = 1; s_btkey_t = millis(); } else s_btkey_down = 0;
        } else if (p[1]) {
            if (p[0] == AVRC_KEY_STOP)          app_remote(RC_STOP, 0);
            else if (p[0] == AVRC_KEY_FORWARD)  app_remote(RC_NEXT, 0);
            else if (p[0] == AVRC_KEY_BACKWARD) app_remote(RC_PREV, 0);
            else if (p[0] == AVRC_KEY_FAST_FWD) app_remote(RC_SEEK_REL, (int16_t)g_set.skip_s);
            else if (p[0] == AVRC_KEY_REWIND)   app_remote(RC_SEEK_REL, (int16_t)-(int)g_set.skip_s);
            else if (p[0] == AVRC_KEY_VOL_UP)   set_volume(g_set.volume + 5);
            else if (p[0] == AVRC_KEY_VOL_DOWN) set_volume(g_set.volume - 5);
        }
        break;
    case BT_EVT_HFP_KEY:
        if (len < 1) break;
        /* In HFP mode the headset's main button sends answer/hang-up; treat
         * it as a press of the virtual key (auto-released in poll_inputs).
         * 在 HFP 模式下，耳机主按键发送接听/挂断；把它当作一次虚拟按键按下
         * （在 poll_inputs 中自动松开）。 */
        if (p[0] == HFP_KEY_ANSWER || p[0] == HFP_KEY_HANGUP) { s_btkey_down = 1; s_btkey_t = millis(); }
        else if (p[0] == HFP_KEY_REDIAL)    app_remote(RC_STOP, 0);         /* double press on most headsets / 大多数耳机上为双击 */
        else if (p[0] == HFP_KEY_VOICE_REC) app_remote(RC_PRACTICE, 0);     /* long press / 长按 */
        break;
    case BT_EVT_REMOTE_CMD: {
        struct link_remote_cmd c;
        if (len < sizeof c) break;
        memcpy(&c, p, sizeof c);
        LOGI("app", "watch command %u arg %d", c.cmd, c.arg);
        app_remote(c.cmd, c.arg);
        break;
    }
    case BT_EVT_BLE_STATE:
        if (len >= 1) { g_app.ble_connected = p[0]; app_toast(p[0] ? "Phone/watch connected" : "Phone/watch disconnected"); }
        break;
    default: break;
    }
}

/* Send MSG_STATUS to the phone/watch: play state, battery, speed, volume,
 * position, last score, timer minutes, title. Sent every 1 s from app_loop()
 * and on BT_EVT_HELLO. bt_remote_send() queues it as AT+GATTSEND, or returns
 * -1 at once when no phone/watch is connected over BLE (cheap to call).
 * play_state: 0 stopped, 1 playing, 2 paused, 3 recording, 4 practising.
 * 向手机/手表发送 MSG_STATUS：播放状态、电池、速度、音量、位置、上次得分、计时器分钟数、
 * 标题。由 app_loop() 每 1 s 发送一次，收到 BT_EVT_HELLO 时也会发送。bt_remote_send()
 * 把它作为 AT+GATTSEND 放入队列；如果没有手机/手表通过 BLE 连接，则立即返回 -1
 * （调用开销很小）。
 * play_state：0 停止，1 播放，2 暂停，3 录音，4 练习中。 */
static void push_watch_status(void)
{
    struct link_status s;
    memset(&s, 0, sizeof s);
    if (rec_active()) s.play_state = 3;
    else if (practice_state() != PR_IDLE) s.play_state = 4;
    else s.play_state = engine_state() == ENG_PLAYING ? 1 : engine_state() == ENG_PAUSED ? 2 : 0;
    s.battery_pct = g_app.battery_pct;
    s.speed_x100 = g_set.speed_x100;
    s.volume_pct = g_set.volume;
    s.position_ms = engine_pos_ms();
    s.duration_ms = engine_duration_ms();
    s.last_score = g_app.last_score;
    /* minutes left, rounded up, saturated to 255 (uint8_t field) */
    /* 剩余分钟数，向上取整，饱和到 255（uint8_t 字段） */
    s.vib_timer_min = (uint8_t)(vt_mode() != VT_OFF ? (vt_remaining_s() + 59u) / 60u > 255u ? 255u : (vt_remaining_s() + 59u) / 60u : 0u);
    const char *base = files_basename(engine_path());
    int i = files_index_of(engine_path());
    strncpy(s.title, i >= 0 ? files_get((uint32_t)i)->show : base, sizeof s.title - 1u);
    bt_remote_send(MSG_STATUS, &s, sizeof s);
}

/* ------------------------------------------------------ battery / power */
/* Li-ion voltage (mV, no load) -> charge %, by linear interpolation in a
 * rough discharge curve. Voltage sags under load (speaker, BT), so the
 * percentage is only approximate. Example: 3725 mV -> 30 + 25*15/50 = 37 %.
 * 锂电池电压（mV，空载）-> 电量 %，在一条粗略的放电曲线上线性插值得到。带负载（扬声器、
 * 蓝牙）时电压会下降，因此百分比只是近似值。例如：3725 mV -> 30 + 25*15/50 = 37 %。 */
static uint8_t battery_pct(uint32_t mv)
{
    static const uint16_t lut[][2] = { {4150,100}, {4000,85}, {3900,70}, {3800,55}, {3750,45},
                                       {3700,30}, {3650,18}, {3550,8}, {3400,0} };
    if (mv >= lut[0][0]) return 100;
    for (unsigned i = 1; i < sizeof lut / sizeof lut[0]; i++)
        if (mv >= lut[i][0])
            return (uint8_t)(lut[i][1] + (mv - lut[i][0]) * (lut[i - 1][1] - lut[i][1]) / (lut[i - 1][0] - lut[i][0]));
    return 0;
}

/* Every 1 s: measure the battery, warn once below 3.55 V, power off after
 * three consecutive readings below 3.40 V (3 s, filters load spikes).
 * The 1.5 s delay before power-off lets the user read the toast; it blocks
 * the loop, which is acceptable because the device is shutting down.
 * 每 1 s：测量电池电压，低于 3.55 V 时警告一次；连续三次读数低于 3.40 V（3 s，
 * 滤除负载尖峰）则关机。关机前延时 1.5 s 让用户看清提示；这会阻塞主循环，
 * 但设备正在关机，所以可以接受。 */
static void poll_battery(void)
{
    static int warned, low_count;
    /* ADC sees VBAT through a resistor divider (board.h VBAT_DIVIDER) */
    /* ADC 通过电阻分压器测量 VBAT（board.h VBAT_DIVIDER） */
    uint32_t mv = (uint32_t)((float)adc_read_mv(ADC_CH_VBAT) * VBAT_DIVIDER);
#ifdef HAS_CHG_STAT
    g_app.charging = pin_low(AB_GPIO_PORT(PIN_CHG_STAT), AB_GPIO_MASK(PIN_CHG_STAT));
#endif
    if (mv < 1000u) { g_app.battery_mv = 0; g_app.battery_pct = 100; return; }   /* no battery: USB powered board / 没有电池：由 USB 供电的电路板 */
    g_app.battery_mv = (uint16_t)mv;
    g_app.battery_pct = battery_pct(mv);
    if (g_app.charging) { warned = 0; low_count = 0; return; }
    if (mv < 3550u && !warned) { warned = 1; app_alert(ALERT_LOW_BATTERY, VIB_HEARTBEAT, g_app.battery_pct, "Battery low - please charge"); }
    if (mv < 3400u) { if (++low_count >= 3) { app_toast("Battery empty"); delay_ms(1500); app_power_off(); } }
    else low_count = 0;
}

/*
 * Make the PLAY button an EXTI wake-up source for STOP mode (falling edge =
 * press, since the button is active low). HAL_GPIO_Init with
 * GPIO_MODE_IT_FALLING (stm32f4xx_hal_gpio.c) does the register steps:
 * SYSCFG clock on, SYSCFG->EXTICR port select, EXTI->FTSR falling edge (RTSR
 * cleared), EXTI->IMR unmasked; the pull-up stays. Then a stale pending flag
 * is cleared (__HAL_GPIO_EXTI_CLEAR_IT, EXTI->PR write 1) and the EXTI IRQ
 * enabled in the NVIC. WFI only wakes on an enabled interrupt, hence the
 * NVIC enable. Priority 0, the NVIC reset value the old code left in place.
 * Only EXTI0/EXTI1 handlers exist below (PLAY is pin 1 on the Discovery,
 * pin 0 on the PCB); the #error above this function stops the build if PLAY
 * moves to another pin, because the startup file's default handler would
 * hang the core on wake-up. Add the matching EXTIx_IRQHandler then.
 * 把 PLAY 按键设为 STOP 模式的 EXTI 唤醒源（下降沿 = 按下，因为按键低电平有效）。
 * 使用 GPIO_MODE_IT_FALLING 的 HAL_GPIO_Init（stm32f4xx_hal_gpio.c）完成寄存器步骤：
 * 打开 SYSCFG 时钟、SYSCFG->EXTICR 选择端口、EXTI->FTSR 下降沿触发（清除 RTSR）、
 * EXTI->IMR 取消屏蔽；上拉保持不变。然后清除残留的挂起标志（__HAL_GPIO_EXTI_CLEAR_IT，
 * EXTI->PR 写 1），并在 NVIC 中使能 EXTI 中断。WFI 只会被已使能的中断唤醒，因此需要
 * 使能 NVIC。优先级 0，即旧代码保留的 NVIC 复位值。
 * 下面只有 EXTI0/EXTI1 的处理函数（PLAY 在 Discovery 板上是引脚 1，在 PCB 上是引脚 0）；
 * 如果 PLAY 改到其他引脚，本函数上方的 #error 会让编译失败，因为启动文件中的默认处理函数
 * 会在唤醒时让内核卡死。那时请添加对应的 EXTIx_IRQHandler。
 */
/* Compile-time check of the PLAY pin number. PIN_BTN_PLAY expands to
 * "GPIOx, n"; AB_GPIO_NUM (board.h) expands the macro first, then keeps n.
 * 编译期检查 PLAY 的引脚号。PIN_BTN_PLAY 展开为 "GPIOx, n"；AB_GPIO_NUM（board.h）
 * 先展开这个宏，再保留 n。 */
#if AB_GPIO_NUM(PIN_BTN_PLAY) > 1
#error "PLAY button is not on pin 0 or 1: add an EXTIx_IRQHandler for its EXTI line in app.c"
#endif
#define PLAY_EXTI_IRQn  (AB_GPIO_NUM(PIN_BTN_PLAY) == 0 ? EXTI0_IRQn : EXTI1_IRQn)

static void setup_wake_button(void)
{
    GPIO_InitTypeDef g = {0};
    g.Pin  = k_btn_pins[IN_PLAY].mask;
    g.Mode = GPIO_MODE_IT_FALLING;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(k_btn_pins[IN_PLAY].port, &g);
    __HAL_GPIO_EXTI_CLEAR_IT(k_btn_pins[IN_PLAY].mask);
    HAL_NVIC_ClearPendingIRQ(PLAY_EXTI_IRQn);
    HAL_NVIC_SetPriority(PLAY_EXTI_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(PLAY_EXTI_IRQn);
}

/* Wake-up only: clear the pending bit so the IRQ does not re-enter forever.
 * The actual work continues in app_power_off() after enter_stop() returns.
 * Not HAL_GPIO_EXTI_IRQHandler(): it would call the global weak
 * HAL_GPIO_EXTI_Callback, which nothing here needs.
 * 仅用于唤醒：清除挂起位，避免中断无限次重复进入。
 * 实际工作在 enter_stop() 返回后于 app_power_off() 中继续。
 * 不用 HAL_GPIO_EXTI_IRQHandler()：它会调用全局弱定义的 HAL_GPIO_EXTI_Callback，
 * 这里并不需要。 */
void EXTI0_IRQHandler(void) { __HAL_GPIO_EXTI_CLEAR_IT(GPIO_PIN_0); }
void EXTI1_IRQHandler(void) { __HAL_GPIO_EXTI_CLEAR_IT(GPIO_PIN_1); }

/* Enter STOP mode (RM0090 5.3.5): all clocks in the 1.2 V domain stop,
 * SRAM and registers are kept, so execution continues after the WFI when
 * an EXTI line (PLAY button or the RTC wake-up timer, EXTI 22) fires.
 * HAL_PWR_EnterSTOPMode (stm32f4xx_hal_pwr.c) sets LPDS (regulator in
 * low-power mode), clears PDDS (STOP, not STANDBY), sets SCB SLEEPDEEP, runs
 * WFI and clears SLEEPDEEP again -- the same steps as before.
 * SysTick does not run in STOP, so millis() does not advance while asleep.
 * 进入 STOP 模式（RM0090 5.3.5）：1.2 V 域中的所有时钟停止，SRAM 和寄存器内容保持，
 * 因此当 EXTI 线（PLAY 按键或 RTC 唤醒定时器，EXTI 22）触发时，从 WFI 之后继续执行。
 * HAL_PWR_EnterSTOPMode（stm32f4xx_hal_pwr.c）设置 LPDS（稳压器处于低功耗模式）、
 * 清除 PDDS（进入 STOP，而不是 STANDBY）、置位 SCB SLEEPDEEP、执行 WFI，然后再清除
 * SLEEPDEEP —— 与以前的步骤相同。
 * SysTick 在 STOP 模式下不运行，因此睡眠期间 millis() 不会前进。 */
static void enter_stop(void)
{
    /* The HAL has no barrier before its WFI: finish all memory writes first.
     * HAL 在 WFI 之前没有屏障指令：先完成所有内存写入。 */
    __DSB();
    HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
    clock_init();                               /* STOP leaves us on HSI 16 MHz / 退出 STOP 后运行在 HSI 16 MHz 上 */
}

/*
 * "Off" = STOP mode loop. Never returns: power-on is a full reset.
 * Sequence: stop practice/recording, save settings and position, fade out
 * with a long vibration (vibra_update driven by hand, 700 ms), power down
 * display, codec, I2S, Bluetooth module, LED and motor, wait for PLAY to be
 * released (else the press that turned us off would wake us at once),
 * arm the PLAY wake-up, then sleep.
 * In the loop: an RTC wake-up (at most every hour, sooner if a vibration
 * timer is due) runs vt_update() and vibrates if a timer fired; a PLAY wake
 * needs the button held for 1 s, then HAL_NVIC_SystemReset() boots normally.
 * Called from the PLAY long hold, the menu (ui.c), auto-off and low battery.
 * "关机" = STOP 模式循环。永不返回：开机就是一次完整复位。
 * 顺序：停止练习/录音，保存设置和位置，用一次长振动淡出（手动驱动 vibra_update，700 ms），
 * 关闭显示屏、音频编解码器（codec）、I2S、蓝牙模块、LED 和振动电机，等待 PLAY 松开
 * （否则让我们关机的那次按键会立即把我们唤醒），设置 PLAY 唤醒，然后睡眠。
 * 在循环中：RTC 唤醒（最多每小时一次；若有振动计时器到期则更早）会运行 vt_update()，
 * 如果计时器触发就振动；PLAY 唤醒需要按住按键 1 s，然后 HAL_NVIC_SystemReset() 正常启动。
 * 由长按 PLAY、菜单（ui.c）、自动关机和电池电量低时调用。
 */
void app_power_off(void)
{
    LOGI("app", "power off");
    usb_port_shutdown();                        /* the drive vanishes from the computer; keyboard 5 V off / U盘从电脑上消失；关闭键盘的 5 V */
    practice_stop();
    rec_stop();
    save_position();
    settings_save();
    engine_pause();
    vibra_play(VIB_LONG);
    for (uint32_t t0 = millis(); millis() - t0 < 700u;) vibra_update(millis());
    oled_power(0);
    wm8960_power_down();
    i2s_audio_stop();
    HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_BT_RESET), AB_GPIO_MASK(PIN_BT_RESET), GPIO_PIN_RESET);              /* Bluetooth module held in reset (lowest current) / 蓝牙模块保持在复位状态（电流最小） */
    led_set(0, 0, 0);
    vib_pwm_set(0);
    while (pin_low(k_btn_pins[IN_PLAY].port, k_btn_pins[IN_PLAY].mask)) { }   /* wait for release / 等待松开 */
    delay_ms(50);
    setup_wake_button();

    for (;;) {
        /* 0 = no RTC wake-up (timer off): only PLAY can wake the device */
        /* 0 = 不设 RTC 唤醒（计时器关闭）：只有 PLAY 能唤醒设备 */
        rtc_set_wakeup(vt_seconds_until_next() ? (vt_seconds_until_next() > 3600u ? 3600u : vt_seconds_until_next()) : 0u);
        enter_stop();
        if (pin_low(k_btn_pins[IN_PLAY].port, k_btn_pins[IN_PLAY].mask)) {
            uint32_t t0 = millis();                 /* must hold PLAY for 1 s to power on / 必须按住 PLAY 1 s 才能开机 */
            while (pin_low(k_btn_pins[IN_PLAY].port, k_btn_pins[IN_PLAY].mask) && millis() - t0 < 1000u) { }
            if (millis() - t0 >= 1000u) HAL_NVIC_SystemReset();   /* clean start, resumes the last file / 干净地重新启动，继续播放上一个文件 */
            continue;
        }
        vt_event_t ev = vt_update();                /* woken by the RTC: timer due? / 被 RTC 唤醒：计时器到期了吗？ */
        if (ev.fired) {
            vibra_play((vib_pattern_t)ev.pattern);
            while (vibra_busy()) vibra_update(millis());
        }
    }
}

/* ------------------------------------------------------------ SD card swap */
/*
 * Stop everything that has a file open on the card, then unmount it.
 * save = 1 (card still in the slot, e.g. before USB mode): first store the
 * play position and settings, while they can still be written.
 * 停止所有在 SD 卡上打开了文件的功能，然后卸载 SD 卡。
 * save = 1（卡仍在卡槽中，例如进入 USB 模式之前）：趁还能写入，先保存播放位置和设置。
 */
static void release_card(int save)
{
    if (practice_state() != PR_IDLE) practice_stop();
    if (rec_active()) { if (g_app.screen == SCR_RECORD) voice_memo_toggle(); else rec_stop(); }
    if (save) {
        save_position();
        settings_save();
    }
    s_gap = 0;
    sub_close(&s_sub);
    ui_card_released();                                 /* e.g. the review list reader / 例如复习列表的读取器 */
    engine_close();                                     /* playback reads from the card / 播放需要从 SD 卡读取 */
    g_app.ab_stage = 0;
    files_unmount();
    g_app.sd_ok = 0;
}

/* Show the folder of the last file and reopen it paused at its position
 * (boot, and after USB mode). Falls back to the root folder.
 * 显示上一个文件所在的文件夹，并在原位置以暂停状态重新打开它（开机时以及 USB 模式之后）。
 * 否则退回到根目录。 */
static void open_start_folder(void)
{
    files_open_dir("/");
    if (g_set.resume && g_set.last_file[0]) {
        /* show the folder of the last file, so NEXT/PREV continue there */
        /* 显示上一个文件所在的文件夹，这样 NEXT/PREV 会在那里继续 */
        char dir[128];
        strncpy(dir, g_set.last_file, sizeof dir - 1u);
        dir[sizeof dir - 1u] = 0;
        char *slash = strrchr(dir, '/');
        if (slash) { *slash = 0; files_open_dir(dir[0] ? dir : "/"); }
        app_open_file(g_set.last_file, g_set.last_pos_ms, 0);
    }
}
/*
 * Called every 1 s. files.c mounts the card once; this keeps that state in
 * step with the card-detect switch (sd_present(), drv/sdcard.c).
 *   removed : stop practice / recording / playback (their files are gone),
 *             close subtitles, unmount, sd_ok = 0. Nothing is written.
 *   inserted: mount again, up to 3 tries one second apart (the contacts
 *             settle while the card slides in). Only on insertion, so an
 *             unreadable card is not re-initialised every second.
 * A read error with the card still present is left to FatFs, which
 * re-initialises the card on its next access.
 * 每 1 s 调用一次。files.c 只挂载一次 SD 卡；本函数让该状态与卡检测开关保持一致
 * （sd_present()，drv/sdcard.c）。
 *   拔出：停止练习 / 录音 / 播放（它们的文件已经不在了），关闭字幕，卸载，sd_ok = 0。
 *         不写入任何内容。
 *   插入：重新挂载，最多尝试 3 次，每次间隔一秒（卡滑入时触点需要时间稳定）。
 *         只在插入时尝试，因此无法读取的卡不会每秒都被重新初始化。
 * 卡仍在时出现的读错误交给 FatFs 处理，它会在下次访问时重新初始化 SD 卡。
 */
static void poll_sd_card(void)
{
    static int s_was_present = -1, s_mount_tries;
    if (s_usb_mode) return;                             /* the computer owns the card / SD 卡由电脑使用 */
    int present = sd_present();
    if (s_was_present < 0) s_was_present = present;     /* first call: boot state / 第一次调用：开机时的状态 */
    if (present && !s_was_present) s_mount_tries = 3;   /* insertion edge / 插入沿 */
    s_was_present = present;

    if (!present && g_app.sd_ok) {
        LOGI("app", "SD card removed");
        release_card(0);                                /* nothing can be written any more / 已经无法再写入任何内容 */
        if (g_app.screen == SCR_FILES) g_app.screen = SCR_PLAYER;
        app_toast("Card removed");
    } else if (present && !g_app.sd_ok && s_mount_tries) {
        s_mount_tries--;
        if (files_mount() == 0) {
            g_app.sd_ok = 1;
            s_mount_tries = 0;
            files_open_dir("/");
            app_toast("Card inserted");
        } else if (!s_mount_tries) {
            app_toast("Card not readable");
        }
    }
}

/* ------------------------------------------------------------ USB drive */
/*
 * A computer on the USB-C cable opens the microSD card as a USB drive
 * (drv/usb_otg.c, drv/usb_msc.c). Only one side may use the card at a time:
 *
 *   computer configures us (it will mount the drive)
 *       -> stop practice / recording / playback, save position + settings,
 *          unmount FatFs, msc_set_medium(1): the card is the computer's.
 *          Screen "USB drive"; playback commands answer "eject first".
 *   computer ejects the drive (START STOP UNIT), cable out, MENU held
 *   for the long-press time, or no configuration for 3 s
 *       -> msc_set_medium(0), mount the card again, reopen the last file
 *          (it may have been deleted: then just the folder list).
 * After an eject or a MENU hold the USB link stays off until the cable is
 * unplugged (s_usb_hold), so the device does not grab the card back.
 * A charger without data lines never configures us: playback goes on.
 *
 * 通过 USB-C 线连接的电脑会把 microSD 卡作为 U盘打开（drv/usb_otg.c、drv/usb_msc.c）。
 * 同一时间只能有一方使用 SD 卡：
 *   电脑配置了我们（它将挂载该驱动器）
 *       -> 停止练习 / 录音 / 播放，保存位置和设置，卸载 FatFs，msc_set_medium(1)：
 *          SD 卡归电脑使用。显示 "USB drive" 界面；播放命令回答 "eject first"（请先弹出）。
 *   电脑弹出驱动器（START STOP UNIT）、拔掉数据线、按住 MENU 达到长按时间，
 *   或 3 s 内没有配置
 *       -> msc_set_medium(0)，重新挂载 SD 卡，重新打开上一个文件
 *          （它可能已被删除：那就只显示文件夹列表）。
 * 弹出或按住 MENU 之后，USB 连接保持关闭，直到拔掉数据线（s_usb_hold），
 * 这样设备不会立即把 SD 卡抢回来。
 * 没有数据线的充电器永远不会配置我们：播放照常进行。
 */
int app_usb_mode(void) { return s_usb_mode; }

static void usb_enter(uint32_t now)
{
    LOGI("app", "USB drive: card handed to the computer");
    if (g_app.sd_ok) release_card(1);
    msc_set_medium(1);
    s_usb_mode = 1;
    s_usb_seen_ms = now;
    g_app.screen = SCR_USB;
    vibra_play(VIB_SHORT);
}

static void usb_leave(const char *why)
{
    LOGI("app", "USB drive: %s, card back", why);
    msc_set_medium(0);
    s_usb_mode = 0;
    g_app.screen = SCR_PLAYER;
    g_app.sd_ok = files_mount() == 0;
    if (g_app.sd_ok) open_start_folder();
    app_toast(g_app.sd_ok ? "%s" : "Card not readable", why);
}

/* On the USB screen only a long MENU press does something: leave USB mode
 * without unplugging (the computer should have ejected the drive first).
 * 在 USB 界面上只有长按 MENU 有作用：不拔线即退出 USB 模式（电脑应该先弹出该驱动器）。 */
static void usb_screen_button(int in, click_event_t e)
{
    if (in == IN_MENU && e == CLICK_LONG) {
        s_usb_hold = 1;
        usb_leave("USB stopped");
    } else if (e == CLICK_SINGLE) {
        app_toast("Eject on PC, unplug");
    }
}

/* Every main-loop pass (usb_poll is cheap when nothing is connected). */
/* 每次主循环都调用（没有连接时 usb_poll 开销很小）。 */
static void usb_process(uint32_t now)
{
    /* USB drive allowed unless held after an eject; keyboard / mouse per
     * setting. usb_port.c picks the role from the cable (drv/usb_port.h).
     * 除非在弹出后被保持关闭，否则允许 U盘模式；键盘 / 鼠标取决于设置。
     * usb_port.c 根据数据线选择角色（drv/usb_port.h）。 */
    usb_port_poll(now, g_set.usb_drive && !s_usb_hold, g_set.usb_keys);
    if (!usb_vbus()) s_usb_hold = 0;                    /* unplugged: the next cable works again / 已拔线：下次插线又能正常工作 */

    if (!s_usb_mode) {
        if (usb_configured() && !s_usb_hold) usb_enter(now);
        return;
    }
    if (usb_configured()) s_usb_seen_ms = now;
    if (msc_ejected())              { s_usb_hold = 1; usb_leave("Ejected"); }
    else if (!usb_vbus())           usb_leave("USB unplugged");
    else if (!g_set.usb_drive)      usb_leave("USB drive off");
    else if (now - s_usb_seen_ms > 3000u) usb_leave("USB stopped");   /* computer gave up on us / 电脑已放弃与我们通信 */
}

/* ------------------------------------------------------------- init/loop */
/*
 * One-time start-up, called from main() after board_init(). Order matters:
 *   - settings_defaults() first, so every module sees valid g_set values
 *     even without an SD card; settings_load() overrides them if mounted.
 *   - the OLED splash early, so the user sees something during the slower
 *     codec / SD / Bluetooth init.
 *   - click detectors after settings_load() (they copy the user's
 *     double-click / long-press times).
 *   - resume the last file (paused) only after the folder is listed.
 * LED: blue while starting, green when ready.
 * Missing hardware (codec, OLED, SD) is logged and tolerated, not fatal.
 * 一次性启动初始化，在 board_init() 之后由 main() 调用。顺序很重要：
 *   - 先调用 settings_defaults()，这样即使没有 SD 卡，每个模块看到的 g_set 值也有效；
 *     如果卡已挂载，settings_load() 会覆盖它们。
 *   - 尽早显示 OLED 启动画面，让用户在较慢的 codec / SD / 蓝牙初始化期间能看到内容。
 *   - 点击检测器在 settings_load() 之后初始化（它们要复制用户的双击 / 长按时间）。
 *   - 只有在列出文件夹之后才（以暂停状态）续播上一个文件。
 * LED：启动时蓝色，就绪后绿色。
 * 缺少的硬件（codec、OLED、SD）只记录日志并容忍，不是致命错误。
 */
void app_init(void)
{
    memset(&g_app, 0, sizeof g_app);
    g_app.last_score = 255;
    settings_defaults();

    for (int i = 0; i <= IN_ENC; i++) pin_input_pullup(k_btn_pins[i].port, k_btn_pins[i].mask);
    pin_input_pullup(AB_GPIO_PORT(PIN_JACK_DETECT), AB_GPIO_MASK(PIN_JACK_DETECT));
#ifdef HAS_CHG_STAT
    pin_input_pullup(AB_GPIO_PORT(PIN_CHG_STAT), AB_GPIO_MASK(PIN_CHG_STAT));
#endif
    led_init();
    led_set(0, 0, 1);
    adc_init();
    encoder_init();
    vibra_init();
    int lsi = rtc_init();
    i2c_init();
    g_app.oled_ok = oled_init() == 0;
    ui_splash();
    g_app.codec_ok = wm8960_init() == 0;
    if (!g_app.codec_ok) LOGE("app", "codec missing: wired audio off, Bluetooth still works");

    g_app.sd_ok = files_mount() == 0;
    if (g_app.sd_ok) settings_load();
    vibra_set_strength(g_set.vib_strength);
    vibra_enable(g_set.vib_enabled);
    if (lsi == 1) LOGI("app", "RTC on LSI (no 32 kHz crystal): timers may drift");

    /* max_clicks: 2 for buttons with no triple-click action (a double click
     * then fires without waiting), 3 for PLAY, PRACTICE and the headsets
     * max_clicks：没有三击动作的按键为 2（这样双击无需等待即可触发），
     * PLAY、PRACTICE 和耳机为 3 */
    for (int i = 0; i < IN_COUNT; i++) {
        click_init(&s_click[i], i == IN_PREV || i == IN_NEXT || i == IN_MENU || i == IN_BT || i == IN_ENC ? 2 : 3);
    }
    hid_clicks_init();                          /* USB keyboard / mouse: same click rules as the buttons / USB 键盘 / 鼠标：与按键相同的点击规则 */
    apply_click_timing();                       /* double-click / long-press times from g_set / 来自 g_set 的双击 / 长按时间 */
    s_click[IN_BTKEY].debounce_ms = 0;          /* events are already clean, no bounce / 事件本身已经干净，没有抖动 */
    s_click[IN_HEADSET].debounce_ms = 40;       /* polled every 10 ms; the ADC level is noisier / 每 10 ms 轮询一次；ADC 电平噪声更大 */

    engine_init();
    engine_set_volume(g_set.volume);
    engine_set_speed((float)g_set.speed_x100 / 100.0f);

    bt_init(g_set.bt_name);                     /* resets + configures the module; auto-connect on BT_EVT_READY / 复位并配置模块；收到 BT_EVT_READY 时自动连接 */

    /* restart the vibration timer that was running before power-off
     * (its countdown starts again from the full duration)
     * 重新启动关机前正在运行的振动计时器（倒计时从完整时长重新开始） */
    if (g_set.vib_mode != VT_OFF) vt_start((vt_mode_t)g_set.vib_mode, g_set.vib_minutes);

    if (g_app.sd_ok) open_start_folder();
    usb_port_init();                            /* USB drive (computer) or keyboard / mouse (OTG adapter) / U盘（电脑）或键盘 / 鼠标（OTG 转接头） */
    console_init();
    g_app.screen = SCR_PLAYER;
    g_app.last_input_ms = millis();
    led_set(0, 1, 0);
    LOGI("app", "ready. SD %s, codec %s, display %s", g_app.sd_ok ? "ok" : "MISSING",
         g_app.codec_ok ? "ok" : "MISSING", g_app.oled_ok ? "ok" : "MISSING");
}

/*
 * One pass of the super-loop; main() calls it forever. Each step does a
 * small slice of work and returns. Periodic jobs use every_ms() timestamps:
 *     2 ms  buttons, knob, BT key          10 ms  wired headset button
 *   100 ms  UI render into the frame buffer 500 ms  vibration timer, jack, autosave
 *     1 s   battery, watch status, LED, auto-off   5 s  module health
 * engine_process() runs twice per pass so the output FIFO is refilled even
 * if a step in between was slow.
 * HINT: to find a step that blocks too long, wrap it with DWT->CYCCNT reads
 *       (168 cycles = 1 us) and log the maximum; the console 'status'
 *       command shows the underrun count.
 * 超级循环（super-loop）的一次迭代；main() 无限次调用它。每一步只做一小部分工作就返回。
 * 周期性任务使用 every_ms() 时间戳（周期见上表）：2 ms 按键、旋钮、蓝牙按键；10 ms 有线
 * 耳机按键；100 ms 把界面渲染到帧缓冲区；500 ms 振动计时器、耳机插孔、自动保存；
 * 1 s 电池、手表状态、LED、自动关机；5 s 模块健康检查。
 * engine_process() 每次迭代运行两次，这样即使中间某一步较慢，输出 FIFO 也能被补满。
 * 提示：要找出阻塞过久的步骤，可以用 DWT->CYCCNT 读数把它包起来（168 个周期 = 1 us）
 *       并记录最大值；控制台 'status' 命令会显示欠载（underrun）次数。
 */
void app_loop(void)
{
    static uint32_t t_in, t_ui, t_slow, t_status, t_ping, t_vt;
    uint32_t now = millis();                            /* note: sampled once, before the work below / 注意：只在下面的工作之前采样一次 */

    engine_process();                                   /* audio first: keep the FIFO full / 音频优先：保持 FIFO 满 */
    usb_process(now);                                   /* USB drive: connect, SCSI commands / U盘：连接、SCSI 命令 */
    bt_poll(on_bt_event);
    if (every_ms(&t_in, 2)) poll_inputs();
    if (g_app.jack && every_ms(&t_slow, 10)) poll_headset_button(now);
    practice_process();
    if (g_app.screen == SCR_RECORD) rec_process();
    engine_process();
    sub_process(&s_sub);                                /* index ~256 bytes of subtitles / 为约 256 字节的字幕建立索引 */
    if (s_sub.overflow && !s_sub_warned) { s_sub_warned = 1; app_toast("Subtitles: first %u lines", (unsigned)SUB_MAX_CUES); }
    gap_process(now);
    ui_process();                                       /* e.g. Review list loading / 例如加载复习列表 */
    vibra_update(now);

    /* Bluetooth music: playback (re)started -> make sure the module streams.
     * A headset pause stops the A2DP stream; our own pause does not.
     * 蓝牙音乐：播放（重新）开始 -> 确保模块在传输音频流。
     * 耳机上的暂停会停止 A2DP 流；我们自己的暂停则不会。 */
    static eng_state_t s_prev_state;
    eng_state_t es = engine_state();
    if (es == ENG_PLAYING && s_prev_state != ENG_PLAYING && engine_route() == ROUTE_BT) bt_resume_stream();
    /* Playback just stopped for ANY reason (button, headset, unplug, gap
     * pause, end of file, ...): store the position now. settings_autosave()
     * below then writes config.ini ~5 s later, while nothing plays.
     * 播放因任何原因（按键、耳机、拔出、间隙停顿、文件结束等）刚刚停止：立即保存位置。
     * 之后下面的 settings_autosave() 会在约 5 s 后、没有播放时写入 config.ini。 */
    if (es != ENG_PLAYING && s_prev_state == ENG_PLAYING) save_position();
    s_prev_state = es;

    /* playlist: what to do at the end of a file */
    /* (REPEAT_ALL and REPEAT_SHUFFLE both go to open_neighbour) */
    /* 播放列表：文件结束时该做什么（REPEAT_ALL 和 REPEAT_SHUFFLE 都调用 open_neighbour） */
    if (engine_state() == ENG_ENDED && practice_state() == PR_IDLE) {
        if (g_set.repeat_mode == REPEAT_ONE) { engine_seek_ms(0); engine_play(); }
        else if (g_set.repeat_mode != REPEAT_OFF) open_neighbour(+1);
        else { engine_stop(); app_alert(ALERT_TRACK_END, VIB_SHORT, 0, "End of file"); }
    }

    if (every_ms(&t_vt, 500)) {
        vt_event_t ev = vt_update();
        if (ev.fired) app_alert(ALERT_TIMER, ev.pattern, vt_mode() == VT_OFF ? 0u : (uint16_t)(vt_remaining_s() / 60u), ev.text);

        /* headphone jack: switch codec output headphones <-> speaker and
         * pause on unplug (like a phone, never blast the speaker)
         * 耳机插孔：在耳机和扬声器之间切换 codec 输出，拔出时暂停
         * （像手机一样，绝不突然从扬声器大声外放） */
        int jack = pin_low(AB_GPIO_PORT(PIN_JACK_DETECT), AB_GPIO_MASK(PIN_JACK_DETECT));            /* low = plug inserted / 低电平 = 插头已插入 */
        if (jack != g_app.jack) {
            g_app.jack = (uint8_t)jack;
            s_hs_no_mic = 0;
            wm8960_select_output(jack);
            if (!jack && engine_route() == ROUTE_WIRED && engine_state() == ENG_PLAYING) engine_pause();   /* unplugged / 已拔出 */
            app_toast(jack ? "Headphones" : "Speaker");
        }
        /* Never write config.ini while audio plays or the recorder writes:
         * the SD write blocks the loop long enough to risk an underrun.
         * Pending changes are written ~5 s after playback stops (see
         * settings.c) and always at power-off. Without a card there is
         * nothing to write to (and each try would re-init the SD driver).
         * 音频播放或录音器写入期间绝不写 config.ini：SD 写入阻塞主循环的时间足以造成欠载。
         * 待保存的更改在播放停止约 5 s 后写入（见 settings.c），关机时一定会写入。
         * 没有 SD 卡时无处可写（而且每次尝试都会重新初始化 SD 驱动）。 */
        if (engine_state() != ENG_PLAYING && !rec_active() && g_app.sd_ok)
            settings_autosave();                            /* writes config.ini if dirty long enough / 如果修改已持续足够久，则写入 config.ini */
    }
    if (every_ms(&t_status, 1000)) {
        poll_sd_card();
        poll_battery();
        push_watch_status();
        if (engine_state() == ENG_PLAYING) save_position();
        /* LED (r, g, b): red = battery < 10 %, green = playing/recording,
         * blue = headset connected
         * LED（r, g, b）：红 = 电池 < 10 %，绿 = 正在播放/录音，蓝 = 耳机已连接 */
        led_set(g_app.battery_pct < 10, engine_state() == ENG_PLAYING || rec_active(), g_app.bt_conn >= BT_CONNECTED);
        /* Auto-off: idle (not playing, recording or practising) for
         * auto_off_min minutes since the last input. The difference is signed:
         * `now` was read at the top of this pass and an input handled later in
         * the same pass sets last_input_ms a little AFTER now. Unsigned, that
         * would wrap to ~4e9 ms and switch the device off right after a press.
         * 自动关机：自上次输入以来空闲（没有播放、录音或练习）达 auto_off_min 分钟。
         * 差值是有符号的：`now` 在本次迭代开头读取，而本次迭代稍后处理的输入会把
         * last_input_ms 设为略晚于 now 的值。如果用无符号数，差值会回绕到约 4e9 ms，
         * 导致按键后设备立即关机。 */
        if (g_set.auto_off_min && engine_state() != ENG_PLAYING && !rec_active() && practice_state() == PR_IDLE && !s_usb_mode &&
            (int32_t)(now - g_app.last_input_ms) > (int32_t)((uint32_t)g_set.auto_off_min * 60000u)) {
            app_toast("Auto power off");
            app_power_off();
        }
    }
    if (every_ms(&t_ping, 5000)) {
        g_app.bt_ok = (uint8_t)(bt_ready() && bt_ms_since_rx() < 15000u);   /* the driver polls the module / 驱动会轮询模块 */
    }
    if (every_ms(&t_ui, 100)) ui_render();              /* draw into RAM, ~10 fps / 绘制到 RAM 中，约 10 fps */
    oled_flush_step();                                  /* send one display page per pass / 每次迭代发送一页显示数据 */
    console_poll();
}
