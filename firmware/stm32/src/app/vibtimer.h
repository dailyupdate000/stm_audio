/*
 * vibtimer.h -- vibration reminders set by the user.
 * vibtimer.h —— 用户设置的振动提醒。
 *
 *   INTERVAL   vibrate every N minutes (e.g. "repeat aloud", posture, breaks)
 *   COUNTDOWN  vibrate once after N minutes (study session length)
 *   POMODORO   N minutes work / 5 min break, long 15 min break every 4th round
 *   ALARM      every day at HH:MM
 *
 *   INTERVAL   每 N 分钟振动一次（例如“大声跟读”、坐姿提醒、休息）
 *   COUNTDOWN  N 分钟后振动一次（学习时段长度）
 *   POMODORO   工作 N 分钟 / 休息 5 分钟，每第 4 轮进行一次 15 分钟的长休息
 *   ALARM      每天 HH:MM 提醒
 *
 * Based on the RTC, so it keeps time while the device sleeps (STOP mode is
 * woken up by the RTC wakeup timer, see app_power_off() in app/app.c). Each event vibrates,
 * shows a toast and is sent to the smartwatch as ALERT_TIMER.
 * 基于 RTC，因此设备休眠时仍能保持计时（STOP 模式由 RTC 唤醒定时器唤醒，
 * 见 app/app.c 中的 app_power_off()）。每个事件都会振动、显示一条 toast 提示，
 * 并以 ALERT_TIMER 发送到智能手表。
 */
#ifndef VIBTIMER_H
#define VIBTIMER_H

#include <stdint.h>

typedef enum { VT_OFF = 0, VT_INTERVAL, VT_COUNTDOWN, VT_POMODORO, VT_ALARM, VT_COUNT } vt_mode_t;

typedef struct {
    int      fired;
    char     text[32];              /* e.g. "Break time! 5 min" / 例如 "Break time! 5 min" */
    uint8_t  pattern;               /* vib_pattern_t */
} vt_event_t;

void        vt_start(vt_mode_t mode, uint16_t minutes);
void        vt_stop(void);
vt_mode_t   vt_mode(void);
uint32_t    vt_remaining_s(void);   /* until the next event / 距下一个事件的剩余时间 */
uint32_t    vt_seconds_until_next(void);   /* for the sleep wakeup timer / 用于休眠唤醒定时器 */
vt_event_t  vt_update(void);        /* app_loop calls it every 500 ms, and after each RTC wake / app_loop 每 500 ms 调用一次，每次 RTC 唤醒后也会调用 */
const char *vt_mode_name(vt_mode_t m);
void        vt_status(char *buf, uint32_t cap);   /* "Pomodoro work 12:34" / 例如 "Pomodoro work 12:34" */

#endif
