/* systime.c -- SysTick 1 ms tick + DWT microsecond delay. */
/*
 * Time base for the whole firmware:
 *   - millis(): 32-bit millisecond counter incremented by SysTick_Handler.
 *     Used everywhere in the main loop for timeouts and periodic work
 *     (see every_ms() in systime.h). Wraps after ~49.7 days, which is why all
 *     comparisons are written as (uint32_t)(now - t0) >= period.
 *   - delay_ms(): sleeps with WFI between ticks (main-loop use only, and only
 *     at init: blocking the loop starves the audio FIFO).
 *   - delay_us(): busy-waits on the DWT cycle counter (CYCCNT, 168 per us).
 *
 * Called from: board_init() -> systime_init(). millis() is safe in any
 * context: a 32-bit aligned read is atomic on Cortex-M4.
 *
 * HINT: SysTick runs at priority 6, below the audio DMA interrupts (1..2), so
 *       a long audio ISR delays a tick but never loses it unless it lasts
 *       more than 1 ms (the pending bit holds only one tick).
 */
#include "systime.h"
#include "board.h"

/* volatile: written in the ISR, read in the main loop */
static volatile uint32_t s_ms;

/* Overrides the weak handler of the startup file. Keep it this tiny. */
void SysTick_Handler(void) { s_ms++; }

void systime_init(void)
{
    /* SysTick reload = HCLK/1000 - 1 (done by SysTick_Config) -> 1 kHz, clock
     * source = processor clock, interrupt enabled. Must run after clock_init(). */
    SysTick_Config(HCLK_HZ / 1000u);
    NVIC_SetPriority(SysTick_IRQn, 6);          /* below audio DMA (1..2) */

    /* DWT cycle counter: needs the trace block enabled (DEMCR.TRCENA, bit 24)
     * before DWT registers can be written. It counts HCLK cycles and wraps
     * every 2^32 / 168 MHz = ~25.6 s. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;   /* enable DWT cycle counter */
    DWT->CYCCNT = 0;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t millis(void) { return s_ms; }

/*
 * Wait between 'ms' - 1 and 'ms' milliseconds (the first tick can come
 * at any time after t0; use ms + 1 for a guaranteed minimum). WFI sleeps the core until the next interrupt
 * (SysTick or any other), which saves a little power.
 * Do not call with interrupts disabled: s_ms would never advance.
 */
void delay_ms(uint32_t ms)
{
    uint32_t t0 = s_ms;
    while ((uint32_t)(s_ms - t0) < ms) { __WFI(); }
}

/*
 * Busy-wait 'us' microseconds using CYCCNT (works with interrupts off).
 * Interrupts that fire during the wait make it longer, never shorter.
 * Limit: us * 168 must fit in 32 bits -> at most ~25 s.
 */
void delay_us(uint32_t us)
{
    uint32_t t0 = DWT->CYCCNT, n = us * (HCLK_HZ / 1000000u);
    while ((uint32_t)(DWT->CYCCNT - t0) < n) { }
}
