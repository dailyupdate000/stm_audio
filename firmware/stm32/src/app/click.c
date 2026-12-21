/* click.c -- see click.h */
/*
 * Click / double / triple / long-press detector, one click_t per input.
 * Pure logic: no hardware, no globals, time is passed in, so it also builds
 * and is tested on the PC (HOST_BUILD).
 *
 * Called from the main loop only (app.c: poll_inputs() every 2 ms for the
 * buttons and the Bluetooth key, poll_headset_button() every 10 ms).
 *
 * State machine, per input:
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
 * Timing: a SINGLE click is reported debounce + double_ms (~370 ms) after the
 * release, unless max_clicks == 1, in which case it is reported at once.
 * At most one event is returned per call.
 *
 * HINT: if an input has no double-click action, init it with max_clicks = 1
 *       so single clicks feel instant.
 * HINT: to debug a button, temporarily LOGI() click_name(e) for every
 *       non-NONE event in on_button() (app.c).
 */
#include "click.h"

/* Defaults (ms). app_init() then overrides double_ms and long_ms from the
 * user settings (double_click_ms, long_press_ms). */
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
 */
click_event_t click_update(click_t *c, int pressed, uint32_t now)
{
    uint8_t p = pressed ? 1u : 0u;

    /* debounce: the level must be stable for debounce_ms */
    if (p != c->raw) { c->raw = p; c->t_raw = now; }      /* restart the timer on every bounce */
    if (c->raw != c->stable && (uint32_t)(now - c->t_raw) >= c->debounce_ms) {
        c->stable = c->raw;
        if (c->stable) {                                   /* press edge */
            c->t_press = now;
            c->long_fired = 0;
            return CLICK_PRESS;
        }
        /* release edge */
        c->t_release = now;
        if (c->long_fired) { c->long_fired = 0; c->clicks = 0; return CLICK_LONG_RELEASE; }
        c->clicks++;
        if (c->clicks >= c->max_clicks) {                  /* no need to wait */
            click_event_t e = clicks_to_event(c->clicks);
            c->clicks = 0;
            return e;
        }
        return CLICK_NONE;                                 /* wait for a further click */
    }

    if (c->stable) {                                       /* held */
        if (!c->long_fired && (uint32_t)(now - c->t_press) >= c->long_ms) {
            c->long_fired = 1;
            c->clicks = 0;                                 /* a long press cancels pending clicks */
            c->t_repeat = now;
            return CLICK_LONG;
        }
        if (c->long_fired && (uint32_t)(now - c->t_repeat) >= c->repeat_ms) {
            c->t_repeat = now;                             /* auto-repeat, e.g. volume/seek */
            return CLICK_REPEAT;
        }
    } else if (c->clicks && (uint32_t)(now - c->t_release) >= c->double_ms) {
        click_event_t e = clicks_to_event(c->clicks);      /* double window expired */
        c->clicks = 0;
        return e;
    }
    return CLICK_NONE;
}

/* Event name for logs. The table order must match click_event_t in click.h.
 * HINT: if you add an event to the enum, add its name here too. */
const char *click_name(click_event_t e)
{
    static const char *const names[] = { "none", "single", "double", "triple",
                                         "long", "repeat", "long-release", "press" };
    return (unsigned)e < sizeof names / sizeof names[0] ? names[e] : "?";
}
