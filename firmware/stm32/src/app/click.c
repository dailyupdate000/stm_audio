/* click.c -- see click.h */
/* click.c —— 见 click.h */
/*
 * Click / double / triple / long-press detector, one click_t per input.
 * Pure logic: no hardware, no globals, time is passed in, so it also builds
 * and is tested on the PC (HOST_BUILD).
 * 单击 / 双击 / 三击 / 长按检测器，每个输入一个 click_t。
 * 纯逻辑：不访问硬件，没有全局变量，时间由调用者传入，因此也能在 PC 上编译和测试（HOST_BUILD）。
 *
 * Called from the main loop only (app.c: poll_inputs() every 2 ms for the
 * buttons and the Bluetooth key, poll_headset_button() every 10 ms).
 * 仅从主循环调用（app.c：poll_inputs() 每 2 ms 处理按键和蓝牙按键，
 * poll_headset_button() 每 10 ms 处理一次）。
 *
 * State machine, per input:
 * 每个输入的状态机：
 *
 *   raw level --(stable for debounce_ms)--> stable level
 *
 *   stable 0->1 : PRESS (t_press = now)
 *   held >= long_ms             : LONG once, then REPEAT every repeat_ms
 *   stable 1->0 after LONG      : LONG_RELEASE
 *   stable 1->0 otherwise       : clicks++; if clicks == max_clicks emit now,
 *                                 else wait double_ms for another press
 *   double_ms passed after last release : SINGLE / DOUBLE / TRIPLE
 *
 * 说明：原始电平（raw level）保持稳定 debounce_ms 后成为稳定电平（消抖）。
 * 稳定电平 0->1：PRESS（t_press = now）；按住 >= long_ms：发出一次 LONG，之后每 repeat_ms
 * 发出 REPEAT；LONG 之后稳定电平 1->0：LONG_RELEASE；其他情况下 1->0：clicks++，若
 * clicks == max_clicks 则立即发出事件，否则等待 double_ms 看是否还有下一次按下；
 * 最后一次松开后经过 double_ms：发出 SINGLE / DOUBLE / TRIPLE。
 *
 * Timing: a SINGLE click is reported debounce + double_ms (~370 ms) after the
 * release, unless max_clicks == 1, in which case it is reported at once.
 * At most one event is returned per call.
 * 时序：SINGLE 单击在松开后 debounce + double_ms（约 370 ms）才上报；但若 max_clicks == 1，
 * 则立即上报。每次调用最多返回一个事件。
 *
 * HINT: if an input has no double-click action, init it with max_clicks = 1
 *       so single clicks feel instant.
 * 提示：如果某个输入没有双击动作，用 max_clicks = 1 初始化它，单击就会即时响应。
 * HINT: to debug a button, temporarily LOGI() click_name(e) for every
 *       non-NONE event in on_button() (app.c).
 * 提示：调试某个按键时，可在 on_button()（app.c）中对每个非 NONE 事件临时用 LOGI()
 *       打印 click_name(e)。
 */
#include "click.h"

/* Defaults (ms). app_init() then overrides double_ms and long_ms from the
 * user settings (double_click_ms, long_press_ms).
 * 默认值（ms）。之后 app_init() 会用用户设置（double_click_ms、long_press_ms）
 * 覆盖 double_ms 和 long_ms。 */
void click_init(click_t *c, uint8_t max_clicks)
{
    c->debounce_ms = 20;
    c->double_ms = 350;
    c->long_ms = 700;
    c->repeat_ms = 150;
    c->max_clicks = max_clicks ? max_clicks : 1u;
    c->raw = c->stable = c->clicks = c->long_fired = 0;
    c->t_raw = c->t_press = c->t_release = c->t_repeat = 0;
}

/* Map a click count to its event; 3 or more counts as a triple. */
/* 把点击次数映射为对应事件；3 次及以上都算三击。 */
static click_event_t clicks_to_event(uint8_t n)
{
    return n >= 3u ? CLICK_TRIPLE : n == 2u ? CLICK_DOUBLE : CLICK_SINGLE;
}

/*
 * Feed the current level and time; returns at most one event.
 *   pressed : nonzero = button down (already inverted for active-low pins)
 *   now     : millis(); all time differences use unsigned wrap-safe math
 * Must be called at least every ~10 ms for the debounce / timeouts to be
 * accurate, or on every edge plus periodically.
 * 输入当前电平和时间；最多返回一个事件。
 *   pressed：非零 = 按键按下（低电平有效的引脚已经取反）
 *   now    ：millis()；所有时间差都用无符号、可安全回绕的运算
 * 必须至少每约 10 ms 调用一次，消抖和超时才准确；或者在每个边沿调用，再加上周期性调用。
 */
click_event_t click_update(click_t *c, int pressed, uint32_t now)
{
    uint8_t p = pressed ? 1u : 0u;

    /* debounce: the level must be stable for debounce_ms */
    /* 消抖：电平必须稳定保持 debounce_ms */
    if (p != c->raw) { c->raw = p; c->t_raw = now; }      /* restart the timer on every bounce / 每次抖动都重新计时 */
    if (c->raw != c->stable && (uint32_t)(now - c->t_raw) >= c->debounce_ms) {
        c->stable = c->raw;
        if (c->stable) {                                   /* press edge / 按下沿 */
            c->t_press = now;
            c->long_fired = 0;
            return CLICK_PRESS;
        }
        /* release edge */
        /* 松开沿 */
        c->t_release = now;
        if (c->long_fired) { c->long_fired = 0; c->clicks = 0; return CLICK_LONG_RELEASE; }
        c->clicks++;
        if (c->clicks >= c->max_clicks) {                  /* no need to wait / 无需再等待 */
            click_event_t e = clicks_to_event(c->clicks);
            c->clicks = 0;
            return e;
        }
        return CLICK_NONE;                                 /* wait for a further click / 等待下一次点击 */
    }

    if (c->stable) {                                       /* held / 按住中 */
        if (!c->long_fired && (uint32_t)(now - c->t_press) >= c->long_ms) {
            c->long_fired = 1;
            c->clicks = 0;                                 /* a long press cancels pending clicks / 长按会取消尚未上报的点击 */
            c->t_repeat = now;
            return CLICK_LONG;
        }
        if (c->long_fired && (uint32_t)(now - c->t_repeat) >= c->repeat_ms) {
            c->t_repeat = now;                             /* auto-repeat, e.g. volume/seek / 自动重复，例如调音量 / 快进快退 */
            return CLICK_REPEAT;
        }
    } else if (c->clicks && (uint32_t)(now - c->t_release) >= c->double_ms) {
        click_event_t e = clicks_to_event(c->clicks);      /* double window expired / 双击时间窗已过 */
        c->clicks = 0;
        return e;
    }
    return CLICK_NONE;
}

/* Event name for logs. The table order must match click_event_t in click.h.
 * HINT: if you add an event to the enum, add its name here too.
 * 用于日志的事件名称。表中顺序必须与 click.h 中的 click_event_t 一致。
 * 提示：如果在枚举中新增事件，也要在这里加上它的名称。 */
const char *click_name(click_event_t e)
{
    static const char *const names[] = { "none", "single", "double", "triple",
                                         "long", "repeat", "long-release", "press" };
    return (unsigned)e < sizeof names / sizeof names[0] ? names[e] : "?";
}
