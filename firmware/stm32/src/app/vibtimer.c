/* vibtimer.c -- see vibtimer.h */
/*
 * Vibration reminder timer (interval / countdown / pomodoro / daily alarm).
 *
 * Time base is the RTC (rtc_seconds(), seconds since 2000-01-01 00:00), not
 * millis(), because it must keep running in STOP mode where SysTick stops.
 *
 * Callers (main loop only):
 *   app_loop()      : vt_update() every 500 ms; a fired event becomes
 *                     app_alert() (vibration + toast + watch ALERT_TIMER).
 *   app_power_off() : vt_seconds_until_next() programs the RTC wake-up, and
 *                     vt_update() runs after each RTC wake from STOP.
 *   app_remote(RC_VIB_TIMER), the Timer screen (ui.c), console: vt_start/stop.
 *
 * The mode and minutes are stored in g_set (vib_mode, vib_minutes), so
 * app_init() can restart the timer after a power cycle. The next-event time
 * itself is not stored: after a reset an interval/countdown starts again
 * from its full length.
 *
 * HINT: to add a timer mode, add it to vt_mode_t before VT_COUNT
 *       (vibtimer.h), give it a name in vt_mode_name(), and handle it in
 *       both vt_start() (first event time) and vt_update() (what happens
 *       when it fires). The Timer screen in ui.c may need a menu entry.
 */
#include "vibtimer.h"
#include "settings.h"
#include "rtc.h"
#include "vibra.h"
#include <stdio.h>
#include <string.h>

static vt_mode_t s_mode;
static uint16_t  s_minutes;         /* interval / countdown / pomodoro work length */
static uint32_t  s_next;            /* rtc_seconds() of the next event */
static uint8_t   s_pomo_round, s_pomo_break;   /* rounds finished, 1 = in a break */
static uint8_t   s_alarm_h, s_alarm_m;          /* alarm time s_next was computed for */

/* Next occurrence of the daily alarm time (g_set.alarm_hour:alarm_min)
 * strictly after 'now'. 86400 = seconds per day; 'day' = today's 00:00.
 * Works because the RTC epoch (2000-01-01 00:00) is itself at midnight. */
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
 */
/* The alarm time can change while the daily alarm runs (Timer screen,
 * console "set", ...). Recompute the next alarm when it did, so the new
 * time applies at once instead of after the old one has fired. */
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
    settings_changed();                     /* saved later by settings_autosave() */
}

void vt_stop(void) { vt_start(VT_OFF, 0); }
vt_mode_t vt_mode(void) { return s_mode; }

/* Seconds until the next event (0 if off or already due). */
uint32_t vt_remaining_s(void)
{
    if (s_mode == VT_OFF) return 0;
    uint32_t now = rtc_seconds();
    alarm_sync(now);
    return s_next > now ? s_next - now : 0u;
}

/* For the STOP-mode RTC wake-up: +1 s so the wake-up lands just after the
 * event time and vt_update() sees it as due; 0 means "no wake-up needed". */
uint32_t vt_seconds_until_next(void) { return s_mode == VT_OFF ? 0u : vt_remaining_s() + 1u; }

/*
 * Check whether the next event is due; if so, return it (fired = 1, text,
 * vibration pattern) and schedule the following one. At most one event per
 * call: if the device slept past several intervals, they collapse into one
 * and the next is scheduled from 'now', not from the missed time.
 *
 * Pomodoro cycle: work (s_minutes) -> break 5 min -> work -> ... ; every 4th
 * break is 15 min. s_pomo_round counts finished work phases.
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
    case VT_COUNTDOWN:                       /* one-shot: switch off and persist that */
        snprintf(e.text, sizeof e.text, "Time is up! (%u min)", s_minutes);
        e.pattern = VIB_TIMER;
        s_mode = VT_OFF;
        g_set.vib_mode = VT_OFF;
        settings_changed();
        break;
    case VT_POMODORO:
        if (!s_pomo_break) {                 /* work phase ended -> break */
            s_pomo_round++;
            uint32_t brk = (s_pomo_round % 4u == 0u) ? 15u : 5u;
            snprintf(e.text, sizeof e.text, "Break time! %lu min", (unsigned long)brk);
            s_next = now + brk * 60u;
            s_pomo_break = 1;
        } else {                             /* break ended -> next work phase */
            snprintf(e.text, sizeof e.text, "Back to work (%u)", s_pomo_round + 1u);
            s_next = now + (uint32_t)s_minutes * 60u;
            s_pomo_break = 0;
        }
        e.pattern = VIB_TIMER;
        break;
    case VT_ALARM:
        snprintf(e.text, sizeof e.text, "Alarm %02u:%02u", g_set.alarm_hour, g_set.alarm_min);
        e.pattern = VIB_TIMER;
        s_next = next_alarm(now);            /* same time tomorrow */
        break;
    default:
        e.fired = 0;
        break;
    }
    return e;
}

/* Display name; the table order must match vt_mode_t. */
const char *vt_mode_name(vt_mode_t m)
{
    static const char *const n[VT_COUNT] = { "Off", "Interval", "Countdown", "Pomodoro", "Daily alarm" };
    return (unsigned)m < VT_COUNT ? n[m] : "?";
}

/* One-line status for the UI, e.g. "Work 12:34", "Interval 1:05:00". */
void vt_status(char *buf, uint32_t cap)
{
    if (s_mode == VT_OFF) { snprintf(buf, cap, "Timer off"); return; }
    uint32_t r = vt_remaining_s();
    const char *what = s_mode == VT_POMODORO ? (s_pomo_break ? "Break" : "Work") : vt_mode_name(s_mode);
    /* h:mm:ss above one hour, else mm:ss */
    if (r >= 3600u) snprintf(buf, cap, "%s %lu:%02lu:%02lu", what, (unsigned long)(r / 3600u), (unsigned long)(r / 60u % 60u), (unsigned long)(r % 60u));
    else            snprintf(buf, cap, "%s %02lu:%02lu", what, (unsigned long)(r / 60u), (unsigned long)(r % 60u));
}
