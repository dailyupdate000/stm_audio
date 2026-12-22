/*
 * rtc.h -- real-time clock (RM0090 section 26).
 * rtc.h —— 实时时钟（RTC，RM0090 section 26）。
 * Runs from the 32.768 kHz LSE crystal; falls back to the ~32 kHz LSI
 * (drifts up to several %) if the crystal does not start (e.g. a Discovery
 * board without X3). Used for: vibration timers / alarms, file timestamps,
 * statistics, and waking from STOP mode.
 * 由 32.768 kHz LSE 晶振驱动；若晶振无法起振（例如没有焊 X3 的 Discovery 板），
 * 则退回到约 32 kHz 的 LSI（漂移可达百分之几）。用途：振动定时器 / 闹钟、文件
 * 时间戳、统计数据，以及从 STOP 模式唤醒。
 */
#ifndef RTC_H
#define RTC_H

#include <stdint.h>

typedef struct {
    uint16_t year;                  /* 2000..2099 */
    uint8_t  month, day, hour, min, sec, weekday;   /* weekday 1 = Monday / weekday 1 = 星期一 */
} rtc_time_t;

int      rtc_init(void);            /* 0 = LSE, 1 = LSI fallback, <0 error / 0 = LSE，1 = 退回 LSI，<0 出错 */
void     rtc_get(rtc_time_t *t);
void     rtc_set(const rtc_time_t *t);
uint32_t rtc_seconds(void);         /* seconds since 2000-01-01 00:00 / 自 2000-01-01 00:00 起的秒数 */
int      rtc_using_lsi(void);
/* Periodic wakeup from STOP mode every 'seconds' (0 = off).
 * 每隔 'seconds' 秒从 STOP 模式周期性唤醒（0 = 关闭）。 */
void     rtc_set_wakeup(uint32_t seconds);

#endif
