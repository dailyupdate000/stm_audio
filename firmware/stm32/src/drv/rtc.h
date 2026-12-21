/*
 * rtc.h -- real-time clock (RM0090 section 26).
 * Runs from the 32.768 kHz LSE crystal; falls back to the ~32 kHz LSI
 * (drifts up to several %) if the crystal does not start (e.g. a Discovery
 * board without X3). Used for: vibration timers / alarms, file timestamps,
 * statistics, and waking from STOP mode.
 */
#ifndef RTC_H
#define RTC_H

#include <stdint.h>

typedef struct {
    uint16_t year;                  /* 2000..2099 */
    uint8_t  month, day, hour, min, sec, weekday;   /* weekday 1 = Monday */
} rtc_time_t;

int      rtc_init(void);            /* 0 = LSE, 1 = LSI fallback, <0 error */
void     rtc_get(rtc_time_t *t);
void     rtc_set(const rtc_time_t *t);
uint32_t rtc_seconds(void);         /* seconds since 2000-01-01 00:00 */
int      rtc_using_lsi(void);
/* Periodic wakeup from STOP mode every 'seconds' (0 = off). */
void     rtc_set_wakeup(uint32_t seconds);

#endif
