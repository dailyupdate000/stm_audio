/*
 * click.h -- one click detector for every button-like input.
 * click.h —— 适用于所有类按键输入的统一点击检测器。
 *
 * Inputs that feed it:
 * 为它提供输入的来源：
 *   - the 6 device buttons and the encoder push (GPIO, sampled every 1 ms)
 *   - 设备上的 6 个按键和编码器按压（GPIO，每 1 ms 采样一次）
 *   - the wired headset button (ADC on the mic line)
 *   - 有线耳机按键（麦克风线路上的 ADC）
 *   - Bluetooth headset keys (AVRCP PLAY/PAUSE press/release events)
 *   - 蓝牙耳机按键（AVRCP PLAY/PAUSE 按下/释放事件）
 * so "click = play/pause, double click = stop, long press = ..." behaves the
 * same on every device, as users expect from phones.
 * 因此“单击 = 播放/暂停，双击 = 停止，长按 = ……”在每种设备上表现一致，
 * 符合用户在手机上的使用习惯。
 *
 * Usage: call click_update(&c, is_pressed, now_ms) regularly (>= every 10 ms)
 * or on every press/release edge, then act on the returned event.
 * 用法：定期（至少每 10 ms 一次）或在每次按下/释放边沿调用
 * click_update(&c, is_pressed, now_ms)，然后根据返回的事件执行相应操作。
 */
#ifndef CLICK_H
#define CLICK_H

#include "platform.h"

typedef enum {
    CLICK_NONE = 0,
    CLICK_SINGLE,       /* released, no second press within the double window / 已释放，且在双击时间窗内没有第二次按下 */
    CLICK_DOUBLE,
    CLICK_TRIPLE,
    CLICK_LONG,         /* held for long_ms (fires once, while still held)     / 按住达到 long_ms（仍按住时触发一次） */
    CLICK_REPEAT,       /* keeps firing every repeat_ms while held after LONG  / LONG 之后继续按住时每 repeat_ms 触发一次 */
    CLICK_LONG_RELEASE, /* released after a LONG                               / LONG 之后释放 */
    CLICK_PRESS,        /* raw press edge (optional immediate feedback)        / 原始按下边沿（可选的即时反馈） */
} click_event_t;

typedef struct {
    /* configuration */
    /* 配置 */
    uint16_t debounce_ms;   /* default 20  / 默认 20 */
    uint16_t double_ms;     /* default 350 (user setting "double click speed") / 默认 350（用户设置项“双击速度”） */
    uint16_t long_ms;       /* default 700 / 默认 700 */
    uint16_t repeat_ms;     /* default 150 / 默认 150 */
    uint8_t  max_clicks;    /* 1 = no double-click wait (instant single), 2, 3 / 1 = 不等待双击（立即单击），2，3 */
    /* state */
    /* 状态 */
    uint8_t  raw, stable, clicks, long_fired;
    uint32_t t_raw, t_press, t_release, t_repeat;
} click_t;

void          click_init(click_t *c, uint8_t max_clicks);
click_event_t click_update(click_t *c, int pressed, uint32_t now_ms);
const char   *click_name(click_event_t e);

#endif
