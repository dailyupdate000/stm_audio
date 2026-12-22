/* systime.h -- 1 kHz SysTick time base and busy-wait delays. */
/* systime.h —— 1 kHz 的 SysTick 时基和忙等待延时。 */
#ifndef SYSTIME_H
#define SYSTIME_H

#include <stdint.h>

void     systime_init(void);
uint32_t millis(void);                  /* wraps after 49.7 days; compare with (int32_t)(a-b) / 49.7 天后回绕；请用 (int32_t)(a-b) 比较 */
void     delay_ms(uint32_t ms);
void     delay_us(uint32_t us);         /* DWT cycle counter based / 基于 DWT 周期计数器 */

/* true once per period; *last is caller state */
/* 每个周期返回一次 true；*last 是调用者保存的状态 */
static inline int every_ms(uint32_t *last, uint32_t period)
{
    uint32_t now = millis();
    if ((uint32_t)(now - *last) >= period) { *last = now; return 1; }
    return 0;
}

#endif
