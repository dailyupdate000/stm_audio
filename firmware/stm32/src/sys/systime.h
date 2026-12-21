/* systime.h -- 1 kHz SysTick time base and busy-wait delays. */
#ifndef SYSTIME_H
#define SYSTIME_H

#include <stdint.h>

void     systime_init(void);
uint32_t millis(void);                  /* wraps after 49.7 days; compare with (int32_t)(a-b) */
void     delay_ms(uint32_t ms);
void     delay_us(uint32_t us);         /* DWT cycle counter based */

/* true once per period; *last is caller state */
static inline int every_ms(uint32_t *last, uint32_t period)
{
    uint32_t now = millis();
    if ((uint32_t)(now - *last) >= period) { *last = now; return 1; }
    return 0;
}

#endif
