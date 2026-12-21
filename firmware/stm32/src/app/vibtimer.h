/*
 * vibtimer.h -- vibration reminders set by the user.
 *
 *   INTERVAL   vibrate every N minutes (e.g. "repeat aloud", posture, breaks)
 *   COUNTDOWN  vibrate once after N minutes (study session length)
 *   POMODORO   N minutes work / 5 min break, long 15 min break every 4th round
 *   ALARM      every day at HH:MM
 *
 * Based on the RTC, so it keeps time while the device sleeps (STOP mode is
 * woken up by the RTC wakeup timer, see app_power_off() in app/app.c). Each event vibrates,
 * shows a toast and is sent to the smartwatch as ALERT_TIMER.
 */
#ifndef VIBTIMER_H
#define VIBTIMER_H

#include <stdint.h>

typedef enum { VT_OFF = 0, VT_INTERVAL, VT_COUNTDOWN, VT_POMODORO, VT_ALARM, VT_COUNT } vt_mode_t;

typedef struct {
    int      fired;
    char     text[32];              /* e.g. "Break time! 5 min" */
    uint8_t  pattern;               /* vib_pattern_t */
} vt_event_t;

void        vt_start(vt_mode_t mode, uint16_t minutes);
void        vt_stop(void);
vt_mode_t   vt_mode(void);
uint32_t    vt_remaining_s(void);   /* until the next event */
uint32_t    vt_seconds_until_next(void);   /* for the sleep wakeup timer */
vt_event_t  vt_update(void);        /* app_loop calls it every 500 ms, and after each RTC wake */
const char *vt_mode_name(vt_mode_t m);
void        vt_status(char *buf, uint32_t cap);   /* "Pomodoro work 12:34" */

#endif
