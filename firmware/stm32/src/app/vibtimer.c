/* vibtimer.c -- see vibtimer.h */
/* vibtimer.c —— 见 vibtimer.h */
/*
 * Vibration reminder timer (interval / countdown / pomodoro / daily alarm).
 * 振动提醒定时器（间隔 / 倒计时 / 番茄钟 / 每日闹钟）。
 *
 * Time base is the RTC (rtc_seconds(), seconds since 2000-01-01 00:00), not
 * millis(), because it must keep running in STOP mode where SysTick stops.
 * 时间基准是 RTC（rtc_seconds()，自 2000-01-01 00:00 起的秒数），而不是
 * millis()，因为它必须在 SysTick 停止的 STOP 模式下继续运行。
 *
 * Callers (main loop only):
 *   app_loop()      : vt_update() every 500 ms; a fired event becomes
 *                     app_alert() (vibration + toast + watch ALERT_TIMER).
 *   app_power_off() : vt_seconds_until_next() programs the RTC wake-up, and
 *                     vt_update() runs after each RTC wake from STOP.
 *   app_remote(RC_VIB_TIMER), the Timer screen (ui.c), console: vt_start/stop.
 * 调用者（仅限主循环）：
 *   app_loop()      ：每 500 ms 调用 vt_update()；触发的事件会变成
 *                     app_alert()（振动 + toast 提示 + 手表 ALERT_TIMER）。
 *   app_power_off() ：用 vt_seconds_until_next() 设定 RTC 唤醒，
 *                     每次 RTC 将设备从 STOP 唤醒后运行 vt_update()。
 *   app_remote(RC_VIB_TIMER)、Timer 界面（ui.c）、控制台：调用 vt_start/stop。
 *
 * The mode and minutes are stored in g_set (vib_mode, vib_minutes), so
 * app_init() can restart the timer after a power cycle. The next-event time
 * itself is not stored: after a reset an interval/countdown starts again
 * from its full length.
 * 模式和分钟数保存在 g_set（vib_mode、vib_minutes）中，因此 app_init()
 * 可以在断电重启后重新启动定时器。下一个事件的时间本身不保存：复位后，
 * 间隔/倒计时会从完整时长重新开始。
 *
 * HINT: to add a timer mode, add it to vt_mode_t before VT_COUNT
 *       (vibtimer.h), give it a name in vt_mode_name(), and handle it in
 *       both vt_start() (first event time) and vt_update() (what happens
 *       when it fires). The Timer screen in ui.c may need a menu entry.
 * 提示：要新增一种定时器模式，请将其加到 vt_mode_t 中 VT_COUNT 之前
 *       （vibtimer.h），在 vt_mode_name() 中为其命名，并在 vt_start()
 *       （首个事件时间）和 vt_update()（触发时的行为）中都处理它。
 *       ui.c 中的 Timer 界面可能需要增加一个菜单项。
 */
#include "vibtimer.h"
#include "settings.h"
#include "rtc.h"
#include "vibra.h"
#include <stdio.h>
#include <string.h>

static vt_mode_t s_mode;
static uint16_t  s_minutes;         /* interval / countdown / pomodoro work length / 间隔 / 倒计时 / 番茄钟工作时长 */
static uint32_t  s_next;            /* rtc_seconds() of the next event / 下一个事件的 rtc_seconds() */
static uint8_t   s_pomo_round, s_pomo_break;   /* rounds finished, 1 = in a break / 已完成的轮数，1 = 处于休息中 */
static uint8_t   s_alarm_h, s_alarm_m;          /* alarm time s_next was computed for / 计算 s_next 时所依据的闹钟时间 */

/* Next occurrence of the daily alarm time (g_set.alarm_hour:alarm_min)
 * strictly after 'now'. 86400 = seconds per day; 'day' = today's 00:00.
 * Works because the RTC epoch (2000-01-01 00:00) is itself at midnight.
 * 每日闹钟时间（g_set.alarm_hour:alarm_min）在 'now' 之后（严格大于）的
 * 下一次出现时刻。86400 = 每天的秒数；'day' = 今天的 00:00。
 * 之所以可行，是因为 RTC 纪元（2000-01-01 00:00）本身就是午夜。 */
static uint32_t next_alarm(uint32_t now)
{
    s_alarm_h = g_set.alarm_hour;
    s_alarm_m = g_set.alarm_min;
    uint32_t day = now - now % 86400u;
    uint32_t t = day + (uint32_t)g_set.alarm_hour * 3600u + (uint32_t)g_set.alarm_min * 60u;
    return t > now ? t : t + 86400u;
}

/*
 * Start (or restart) a timer. minutes = 0 is treated as 1. Any running
 * timer is replaced; pomodoro restarts at round 0 in a work phase.
 * Unknown modes switch the timer off. Persists the mode (and minutes,
 * except for the alarm, whose time lives in alarm_hour/alarm_min).
 * 启动（或重新启动）定时器。minutes = 0 按 1 处理。正在运行的定时器
 * 会被替换；番茄钟从第 0 轮的工作阶段重新开始。未知模式会关闭定时器。
 * 会持久保存模式（以及分钟数，闹钟除外，其时间保存在 alarm_hour/alarm_min 中）。
 */
/* The alarm time can change while the daily alarm runs (Timer screen,
 * console "set", ...). Recompute the next alarm when it did, so the new
 * time applies at once instead of after the old one has fired.
 * 每日闹钟运行期间，闹钟时间可能被修改（Timer 界面、控制台 "set" 等）。
 * 一旦修改就重新计算下一次闹钟，使新时间立即生效，而不是等旧闹钟触发之后。 */
static void alarm_sync(uint32_t now)
{
    if (s_mode == VT_ALARM && (g_set.alarm_hour != s_alarm_h || g_set.alarm_min != s_alarm_m))
        s_next = next_alarm(now);
}

void vt_start(vt_mode_t mode, uint16_t minutes)
{
    uint32_t now = rtc_seconds();
    s_mode = mode;
    s_minutes = minutes ? minutes : 1u;
    s_pomo_round = 0;
    s_pomo_break = 0;
    switch (mode) {
    case VT_INTERVAL:
    case VT_COUNTDOWN:
    case VT_POMODORO: s_next = now + (uint32_t)s_minutes * 60u; break;
    case VT_ALARM:    s_next = next_alarm(now); break;
    default:          s_mode = VT_OFF; break;
    }
    g_set.vib_mode = (uint8_t)s_mode;
    if (mode != VT_ALARM && mode != VT_OFF) g_set.vib_minutes = s_minutes;
    settings_changed();                     /* saved later by settings_autosave() / 稍后由 settings_autosave() 保存 */
}

void vt_stop(void) { vt_start(VT_OFF, 0); }
vt_mode_t vt_mode(void) { return s_mode; }

/* Seconds until the next event (0 if off or already due). */
/* 距下一个事件的秒数（关闭或已到期时为 0）。 */
uint32_t vt_remaining_s(void)
{
    if (s_mode == VT_OFF) return 0;
    uint32_t now = rtc_seconds();
    alarm_sync(now);
    return s_next > now ? s_next - now : 0u;
}

/* For the STOP-mode RTC wake-up: +1 s so the wake-up lands just after the
 * event time and vt_update() sees it as due; 0 means "no wake-up needed".
 * 用于 STOP 模式下的 RTC 唤醒：加 1 s，使唤醒恰好发生在事件时间之后，
 * 让 vt_update() 认为事件已到期；0 表示“无需唤醒”。 */
uint32_t vt_seconds_until_next(void) { return s_mode == VT_OFF ? 0u : vt_remaining_s() + 1u; }

/*
 * Check whether the next event is due; if so, return it (fired = 1, text,
 * vibration pattern) and schedule the following one. At most one event per
 * call: if the device slept past several intervals, they collapse into one
 * and the next is scheduled from 'now', not from the missed time.
 * 检查下一个事件是否到期；若到期则返回它（fired = 1、文本、振动模式），
 * 并安排再下一个事件。每次调用最多返回一个事件：如果设备休眠期间错过了
 * 多个间隔，它们会合并为一个，且下一个事件从 'now' 开始计算，而不是从错过的时间开始。
 *
 * Pomodoro cycle: work (s_minutes) -> break 5 min -> work -> ... ; every 4th
 * break is 15 min. s_pomo_round counts finished work phases.
 * 番茄钟循环：工作（s_minutes）-> 休息 5 分钟 -> 工作 -> ……；每第 4 次
 * 休息为 15 分钟。s_pomo_round 统计已完成的工作阶段数。
 */
vt_event_t vt_update(void)
{
    vt_event_t e;
    memset(&e, 0, sizeof e);
    if (s_mode == VT_OFF) return e;
    uint32_t now = rtc_seconds();
    alarm_sync(now);
    if (now < s_next) return e;

    e.fired = 1;
    switch (s_mode) {
    case VT_INTERVAL:
        snprintf(e.text, sizeof e.text, "%u min reminder", s_minutes);
        e.pattern = VIB_TRIPLE;
        s_next = now + (uint32_t)s_minutes * 60u;
        break;
    case VT_COUNTDOWN:                       /* one-shot: switch off and persist that / 单次触发：关闭并持久保存该状态 */
        snprintf(e.text, sizeof e.text, "Time is up! (%u min)", s_minutes);
        e.pattern = VIB_TIMER;
        s_mode = VT_OFF;
        g_set.vib_mode = VT_OFF;
        settings_changed();
        break;
    case VT_POMODORO:
        if (!s_pomo_break) {                 /* work phase ended -> break / 工作阶段结束 -> 休息 */
            s_pomo_round++;
            uint32_t brk = (s_pomo_round % 4u == 0u) ? 15u : 5u;
            snprintf(e.text, sizeof e.text, "Break time! %lu min", (unsigned long)brk);
            s_next = now + brk * 60u;
            s_pomo_break = 1;
        } else {                             /* break ended -> next work phase / 休息结束 -> 下一个工作阶段 */
            snprintf(e.text, sizeof e.text, "Back to work (%u)", s_pomo_round + 1u);
            s_next = now + (uint32_t)s_minutes * 60u;
            s_pomo_break = 0;
        }
        e.pattern = VIB_TIMER;
        break;
    case VT_ALARM:
        snprintf(e.text, sizeof e.text, "Alarm %02u:%02u", g_set.alarm_hour, g_set.alarm_min);
        e.pattern = VIB_TIMER;
        s_next = next_alarm(now);            /* same time tomorrow / 明天同一时间 */
        break;
    default:
        e.fired = 0;
        break;
    }
    return e;
}

/* Display name; the table order must match vt_mode_t. */
/* 显示名称；表中顺序必须与 vt_mode_t 一致。 */
const char *vt_mode_name(vt_mode_t m)
{
    static const char *const n[VT_COUNT] = { "Off", "Interval", "Countdown", "Pomodoro", "Daily alarm" };
    return (unsigned)m < VT_COUNT ? n[m] : "?";
}

/* One-line status for the UI, e.g. "Work 12:34", "Interval 1:05:00". */
/* 供 UI 显示的单行状态，例如 "Work 12:34"、"Interval 1:05:00"。 */
void vt_status(char *buf, uint32_t cap)
{
    if (s_mode == VT_OFF) { snprintf(buf, cap, "Timer off"); return; }
    uint32_t r = vt_remaining_s();
    const char *what = s_mode == VT_POMODORO ? (s_pomo_break ? "Break" : "Work") : vt_mode_name(s_mode);
    /* h:mm:ss above one hour, else mm:ss */
    /* 超过一小时显示 h:mm:ss，否则显示 mm:ss */
    if (r >= 3600u) snprintf(buf, cap, "%s %lu:%02lu:%02lu", what, (unsigned long)(r / 3600u), (unsigned long)(r / 60u % 60u), (unsigned long)(r % 60u));
    else            snprintf(buf, cap, "%s %02lu:%02lu", what, (unsigned long)(r / 60u), (unsigned long)(r % 60u));
}
