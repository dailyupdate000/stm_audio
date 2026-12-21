/*
 * click.h -- one click detector for every button-like input.
 *
 * Inputs that feed it:
 *   - the 6 device buttons and the encoder push (GPIO, sampled every 1 ms)
 *   - the wired headset button (ADC on the mic line)
 *   - Bluetooth headset keys (AVRCP PLAY/PAUSE press/release events)
 * so "click = play/pause, double click = stop, long press = ..." behaves the
 * same on every device, as users expect from phones.
 *
 * Usage: call click_update(&c, is_pressed, now_ms) regularly (>= every 10 ms)
 * or on every press/release edge, then act on the returned event.
 */
#ifndef CLICK_H
#define CLICK_H

#include "platform.h"

typedef enum {
    CLICK_NONE = 0,
    CLICK_SINGLE,       /* released, no second press within the double window */
    CLICK_DOUBLE,
    CLICK_TRIPLE,
    CLICK_LONG,         /* held for long_ms (fires once, while still held)     */
    CLICK_REPEAT,       /* keeps firing every repeat_ms while held after LONG  */
    CLICK_LONG_RELEASE, /* released after a LONG                               */
    CLICK_PRESS,        /* raw press edge (optional immediate feedback)        */
} click_event_t;

typedef struct {
    /* configuration */
    uint16_t debounce_ms;   /* default 20  */
    uint16_t double_ms;     /* default 350 (user setting "double click speed") */
    uint16_t long_ms;       /* default 700 */
    uint16_t repeat_ms;     /* default 150 */
    uint8_t  max_clicks;    /* 1 = no double-click wait (instant single), 2, 3 */
    /* state */
    uint8_t  raw, stable, clicks, long_fired;
    uint32_t t_raw, t_press, t_release, t_repeat;
} click_t;

void          click_init(click_t *c, uint8_t max_clicks);
click_event_t click_update(click_t *c, int pressed, uint32_t now_ms);
const char   *click_name(click_event_t e);

#endif
