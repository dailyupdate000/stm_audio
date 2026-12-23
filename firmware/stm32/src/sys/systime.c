/* systime.c -- SysTick 1 ms tick + DWT microsecond delay. */
/* systime.c —— SysTick 1 ms 节拍 + DWT 微秒级延时。 */
/*
 * Time base for the whole firmware:
 *   - millis(): 32-bit millisecond counter incremented by SysTick_Handler.
 *     Used everywhere in the main loop for timeouts and periodic work
 *     (see every_ms() in systime.h). Wraps after ~49.7 days, which is why all
 *     comparisons are written as (uint32_t)(now - t0) >= period.
 *   - delay_ms(): sleeps with WFI between ticks (main-loop use only, and only
 *     at init: blocking the loop starves the audio FIFO).
 *   - delay_us(): busy-waits on the DWT cycle counter (CYCCNT, 168 per us).
 * 整个固件的时间基准：
 *   - millis()：由 SysTick_Handler 递增的 32 位毫秒计数器。
 *     主循环中各处都用它实现超时和周期性任务（见 systime.h 中的 every_ms()）。
 *     约 49.7 天后回绕，因此所有比较都写成 (uint32_t)(now - t0) >= period。
 *   - delay_ms()：在节拍之间用 WFI 休眠（仅限主循环使用，且只在初始化时使用：
 *     阻塞主循环会让音频 FIFO 断供）。
 *   - delay_us()：在 DWT 周期计数器（CYCCNT，每 us 168 个周期）上忙等待。
 *
 * Called from: board_init() -> systime_init(). millis() is safe in any
 * context: a 32-bit aligned read is atomic on Cortex-M4.
 * 调用位置：board_init() -> systime_init()。millis() 在任何上下文中都可安全调用：
 * 在 Cortex-M4 上，32 位对齐读取是原子操作。
 *
 * HINT: SysTick runs at priority 6, below the audio DMA interrupts (1..2), so
 *       a long audio ISR delays a tick but never loses it unless it lasts
 *       more than 1 ms (the pending bit holds only one tick).
 * 提示：SysTick 运行在优先级 6，低于音频 DMA 中断（1..2），因此较长的音频
 *       ISR 会推迟一个节拍，但不会丢失它，除非 ISR 持续超过 1 ms
 *       （挂起位只能保存一个节拍）。
 *
 * The millisecond counter is the HAL's own (uwTick in stm32f4xx_hal.c):
 * SysTick_Handler calls HAL_IncTick(), millis() returns HAL_GetTick(), so
 * the HAL's timeouts and the firmware's timestamps are one clock.
 * 毫秒计数器就是 HAL 自己的（stm32f4xx_hal.c 中的 uwTick）：SysTick_Handler
 * 调用 HAL_IncTick()，millis() 返回 HAL_GetTick()，因此 HAL 的超时和固件的
 * 时间戳是同一个时钟。
 */
#include "systime.h"
#include "board.h"

/* SysTick priority below the audio DMA interrupts (1..2), see the HINT above
 * SysTick 优先级，低于音频 DMA 中断（1..2），见上面的提示 */
#define SYSTICK_PRIO 6u

/* Overrides the weak handler of the startup file. Keep it this tiny. */
/* 覆盖启动文件中的弱定义处理函数。请保持它如此精简。 */
void SysTick_Handler(void) { HAL_IncTick(); }

void systime_init(void)
{
    /* SysTick reload = HCLK/1000 - 1 -> 1 kHz, clock source = processor
     * clock, interrupt enabled. HAL_Init() already started SysTick at the HSI
     * clock with TICK_INT_PRIORITY (15, stm32f4xx_hal_conf.h), and
     * HAL_RCC_ClockConfig() re-ran it for 168 MHz. HAL_InitTick(6)
     * (stm32f4xx_hal.c) sets priority 6 and stores it in uwTickPrio, so every
     * later HAL_RCC_ClockConfig() (clock_init() after STOP) keeps 6.
     * Must run after clock_init().
     * SysTick 重装载值 = HCLK/1000 - 1 -> 1 kHz，时钟源 = 处理器时钟，中断已使能。
     * HAL_Init() 已用 HSI 时钟和 TICK_INT_PRIORITY（15，stm32f4xx_hal_conf.h）启动了
     * SysTick，HAL_RCC_ClockConfig() 又按 168 MHz 重新配置了一次。HAL_InitTick(6)
     * （stm32f4xx_hal.c）设置优先级 6 并保存到 uwTickPrio，因此之后每次
     * HAL_RCC_ClockConfig()（STOP 之后的 clock_init()）都保持 6。
     * 必须在 clock_init() 之后运行。 */
    (void)HAL_InitTick(SYSTICK_PRIO);

    /* DWT cycle counter: needs the trace block enabled (DEMCR.TRCENA, bit 24)
     * before DWT registers can be written. It counts HCLK cycles and wraps
     * every 2^32 / 168 MHz = ~25.6 s. The HAL has no microsecond delay or DWT
     * API, so these core registers are written directly.
     * DWT 周期计数器：必须先使能跟踪模块（DEMCR.TRCENA，bit 24），
     * 才能写 DWT 寄存器。它对 HCLK 周期计数，每 2^32 / 168 MHz = 约 25.6 s 回绕一次。
     * HAL 没有微秒延时或 DWT 接口，因此直接写这些内核寄存器。 */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;   /* enable DWT cycle counter / 使能 DWT 周期计数器 */
    DWT->CYCCNT = 0;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t millis(void) { return HAL_GetTick(); }

/*
 * Wait between 'ms' - 1 and 'ms' milliseconds (the first tick can come
 * at any time after t0; use ms + 1 for a guaranteed minimum). WFI sleeps the core until the next interrupt
 * (SysTick or any other), which saves a little power. Not HAL_Delay(): it
 * busy-waits and adds one extra tick (stm32f4xx_hal.c, HAL_Delay).
 * Do not call with interrupts disabled: the tick would never advance.
 * 等待 'ms' - 1 到 'ms' 毫秒（第一个节拍可能在 t0 之后的任意时刻到来；
 * 若需保证最短时间，请使用 ms + 1）。WFI 让内核休眠直到下一个中断
 * （SysTick 或其他任何中断），可以节省一点功耗。不用 HAL_Delay()：它是忙等待，
 * 并且会多等一个节拍（stm32f4xx_hal.c，HAL_Delay）。
 * 不要在关中断时调用：节拍将永远不会增加。
 */
void delay_ms(uint32_t ms)
{
    uint32_t t0 = HAL_GetTick();
    while ((uint32_t)(HAL_GetTick() - t0) < ms) { __WFI(); }
}

/*
 * Busy-wait 'us' microseconds using CYCCNT (works with interrupts off).
 * Interrupts that fire during the wait make it longer, never shorter.
 * Limit: us * 168 must fit in 32 bits -> at most ~25 s.
 * 使用 CYCCNT 忙等待 'us' 微秒（关中断时也可用）。
 * 等待期间触发的中断只会让等待变长，不会变短。
 * 限制：us * 168 必须能用 32 位表示 -> 最多约 25 s。
 */
void delay_us(uint32_t us)
{
    uint32_t t0 = DWT->CYCCNT, n = us * (HCLK_HZ / 1000000u);
    while ((uint32_t)(DWT->CYCCNT - t0) < n) { }
}
