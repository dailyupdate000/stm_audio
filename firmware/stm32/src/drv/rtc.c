/* rtc.c -- see rtc.h
 * rtc.c —— 参见 rtc.h
 *
 * The on-chip RTC (calendar in BCD registers TR/DR) in the backup domain,
 * driven through the STM32Cube HAL (stm32f4xx_hal_rtc.c / _rtc_ex.c,
 * stm32f4xx_hal_rcc_ex.c for the clock source).
 * Clock: LSE 32.768 kHz crystal (PC14/PC15, Y2 on the PCB) if it starts
 * within 2 s, otherwise the internal LSI (~32 kHz, but it drifts by several
 * percent -- vibration timers and file times will be off). With a backup
 * battery on VBAT the RTC keeps running through resets and power-off, and
 * rtc_init() then leaves it untouched.
 * 位于备份域中的片上 RTC（日历存放在 BCD 寄存器 TR/DR 中），通过 STM32Cube HAL
 * 驱动（stm32f4xx_hal_rtc.c / _rtc_ex.c，时钟源用 stm32f4xx_hal_rcc_ex.c）。
 * 时钟：如果 LSE 32.768 kHz 晶振（PC14/PC15，PCB 上的 Y2）能在 2 s 内
 * 起振则使用它，否则使用内部 LSI（约 32 kHz，但会漂移百分之几——
 * 振动定时器和文件时间都会不准）。VBAT 上接有备用电池时，RTC 在复位
 * 和断电期间持续运行，此时 rtc_init() 不会改动它。
 *
 * Wake-up timer -> EXTI line 22 -> RTC_WKUP_IRQn; used to wake the CPU
 * from sleep/stop for the vibration timer (app/vibtimer.c).
 * 唤醒定时器 -> EXTI line 22 -> RTC_WKUP_IRQn；用于为振动定时器
 * （app/vibtimer.c）把 CPU 从 sleep/stop 中唤醒。
 *
 * Write protection: most RTC registers are locked after reset. Writing them
 * needs PWR_CR.DBP = 1 (backup-domain access, HAL_PWR_EnableBkUpAccess) and
 * the key 0xCA, 0x53 in RTC_WPR (__HAL_RTC_WRITEPROTECTION_DISABLE); any
 * other value re-locks. Calendar writes also need INIT mode. The HAL RTC
 * functions do the unlock / INIT handling themselves.
 * 写保护：复位后大多数 RTC 寄存器处于锁定状态。要写入它们，需要
 * PWR_CR.DBP = 1（允许访问备份域，HAL_PWR_EnableBkUpAccess），并向 RTC_WPR
 * 依次写入密钥 0xCA、0x53（__HAL_RTC_WRITEPROTECTION_DISABLE）；写入任何其他值
 * 都会重新上锁。写日历还需要进入 INIT 模式。HAL 的 RTC 函数会自行处理解锁 / INIT。
 *
 * HINT: if the clock is "stuck" at 2026-01-01 after every power cycle, there
 * is no VBAT backup (or the backup domain was reset). If rtc_init() takes 2 s
 * at boot, the LSE crystal is not oscillating (check load caps / layout, or
 * that the crystal is fitted at all on a DISC1 board).
 * 提示：如果每次断电重启后时钟都“卡在” 2026-01-01，说明没有 VBAT
 * 备用电源（或备份域被复位了）。如果启动时 rtc_init() 耗时 2 s，
 * 说明 LSE 晶振没有起振（检查负载电容/布局，或在 DISC1 板上
 * 确认是否焊了晶振）。
 */
#include "rtc.h"
#include "board.h"

#define RTC_LSE_WAIT_MS   2000u     /* LSE start-up wait (HAL default LSE_STARTUP_TIMEOUT is 5 s) / LSE 起振等待时间（HAL 默认 LSE_STARTUP_TIMEOUT 为 5 s） */
#define RTC_PREDIV_A      127u      /* /128 */
#define RTC_PREDIV_S_LSE  255u      /* 32768 / 128 / 256 = 1 Hz */
#define RTC_PREDIV_S_LSI  249u      /* 32000 / 128 / 250 = 1 Hz */
#define RTC_WKUP_PRIO     0u        /* NVIC priority: unchanged from before (never set = 0) / NVIC 优先级：与以前相同（从未设置 = 0） */

/* The handle is the only driver state (36 B). Instance is set statically so
 * rtc_get() etc. before rtc_init() read the hardware as before instead of
 * dereferencing NULL. Whether LSI is used is read back from RCC_BDCR.RTCSEL
 * (no separate flag any more).
 * 句柄是驱动唯一的状态（36 B）。Instance 静态赋值，这样在 rtc_init() 之前调用
 * rtc_get() 等函数时会像以前一样读硬件，而不会解引用 NULL。是否使用 LSI 直接从
 * RCC_BDCR.RTCSEL 读回（不再单独保存标志）。 */
static RTC_HandleTypeDef s_hrtc = { .Instance = RTC };

/* Shadow-register resync for the wake-up ISR. RSF = the shadow registers that
 * TR/DR reads come from have been refreshed from the calendar. RM0090 (RTC
 * "Reading the calendar"): after waking from STOP, software must clear RSF
 * and wait for it to be set again before reading TR/DR, or it may get a stale
 * time. Takes 2 RTCCLK periods (~61 us). HAL_RTC_WaitForSynchro
 * (stm32f4xx_hal_rtc.c) does the same, but its timeout is HAL_GetTick(),
 * which does not advance inside this priority-0 ISR (SysTick has priority 15):
 * a dead RTC clock would hang forever. So this copy keeps an iteration guard;
 * the register write is the HAL's own expression (RSF lies in the
 * write-protected part of RTC_ISR, hence the unlock).
 * 唤醒中断服务程序中使用的影子寄存器重新同步。RSF = 读取 TR/DR 时所用的影子寄存器
 * 已从日历刷新。RM0090（RTC "Reading the calendar"）：从 STOP 唤醒后，软件必须先清除
 * RSF 并等待它再次置位，然后才能读 TR/DR，否则可能读到过时的时间。需要 2 个 RTCCLK
 * 周期（约 61 us）。HAL_RTC_WaitForSynchro（stm32f4xx_hal_rtc.c）做同样的事，但它的
 * 超时基于 HAL_GetTick()，而在这个优先级为 0 的中断里 tick 不会前进（SysTick 优先级
 * 为 15）：RTC 时钟失效时会永远卡死。所以这里保留一个按循环次数计的超时保护；寄存器
 * 写法与 HAL 自身相同（RSF 位于 RTC_ISR 受写保护的部分，因此需要解锁）。 */
static void wait_sync_isr(void)
{
    __HAL_RTC_WRITEPROTECTION_DISABLE(&s_hrtc);
    s_hrtc.Instance->ISR = (uint32_t)(RTC_RSF_MASK & RTC_ISR_RESERVED_MASK);   /* clear RSF (as HAL_RTC_WaitForSynchro) / 清除 RSF（同 HAL_RTC_WaitForSynchro） */
    __HAL_RTC_WRITEPROTECTION_ENABLE(&s_hrtc);
    /* no __HAL_RTC_ macro reads RSF, hence READ_BIT / 没有读取 RSF 的 __HAL_RTC_ 宏，因此用 READ_BIT */
    for (uint32_t guard = 0; !READ_BIT(s_hrtc.Instance->ISR, RTC_FLAG_RSF) && guard < 200000u; guard++) { }
}

/* Main-loop resync (after a system reset, RM0090): HAL_RTC_WaitForSynchro
 * needs the write protection off (see its @note), 1 s HAL_GetTick timeout.
 * 主循环中的重新同步（系统复位后需要，RM0090）：HAL_RTC_WaitForSynchro 要求先关闭
 * 写保护（见其 @note），超时 1 s（HAL_GetTick）。 */
static void wait_sync(void)
{
    __HAL_RTC_WRITEPROTECTION_DISABLE(&s_hrtc);
    (void)HAL_RTC_WaitForSynchro(&s_hrtc);
    __HAL_RTC_WRITEPROTECTION_ENABLE(&s_hrtc);
}

int rtc_using_lsi(void) { return __HAL_RCC_GET_RTC_SOURCE() == RCC_RTCCLKSOURCE_LSI; }

/* Start the RTC if it is not already running. Returns 1 if it uses LSI,
 * -1 if a HAL call failed. Blocking: up to 2 s waiting for the LSE crystal
 * on a cold start.
 * 如果 RTC 尚未运行则启动它。使用 LSI 时返回 1，HAL 调用失败时返回 -1。
 * 阻塞：冷启动时最多等待 LSE 晶振 2 s。 */
int rtc_init(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();                         /* PWR_CR.DBP: backup domain write access / 允许写备份域 */

    s_hrtc.Instance            = RTC;
    s_hrtc.Init.HourFormat     = RTC_HOURFORMAT_24;
    s_hrtc.Init.AsynchPrediv   = RTC_PREDIV_A;
    s_hrtc.Init.OutPut         = RTC_OUTPUT_DISABLE;
    s_hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    s_hrtc.Init.OutPutType     = RTC_OUTPUT_TYPE_OPENDRAIN;   /* TAFCR reset value / TAFCR 复位值 */

    /* Already running (kept by VBAT): RTCEN set and INITS = the calendar has
     * been initialised at least once (year != 0). HAL_RTC_Init then only
     * marks the handle ready and does not touch the calendar
     * (__HAL_RTC_IS_CALENDAR_INITIALIZED check inside). RCC has no __HAL_
     * macro to read RTCEN, hence READ_BIT. No backup register is needed for
     * this check (none was used before either).
     * 已在运行（由 VBAT 维持）：RTCEN 已置位，且 INITS = 日历至少已初始化过一次
     * （year != 0）。此时 HAL_RTC_Init 只把句柄标为就绪，不会改动日历（其内部有
     * __HAL_RTC_IS_CALENDAR_INITIALIZED 检查）。RCC 没有读取 RTCEN 的 __HAL_ 宏，
     * 因此用 READ_BIT。这个判断不需要备份寄存器（以前也没有用）。 */
    if (READ_BIT(RCC->BDCR, RCC_BDCR_RTCEN) && __HAL_RTC_IS_CALENDAR_INITIALIZED(&s_hrtc)) {
        s_hrtc.Init.SynchPrediv = rtc_using_lsi() ? RTC_PREDIV_S_LSI : RTC_PREDIV_S_LSE;   /* bookkeeping only / 仅作记录 */
        if (HAL_RTC_Init(&s_hrtc) != HAL_OK) return -1;
        wait_sync();                                    /* after a system reset (RM0090) / 系统复位后需要（RM0090） */
        return rtc_using_lsi();
    }

    /* LSE start with our own 2 s limit: HAL_RCC_OscConfig would wait
     * LSE_STARTUP_TIMEOUT (5 s) on a board without crystal.
     * 用我们自己的 2 s 限制启动 LSE：HAL_RCC_OscConfig 在没有晶振的板子上会等待
     * LSE_STARTUP_TIMEOUT（5 s）。 */
    __HAL_RCC_LSE_CONFIG(RCC_LSE_ON);
    uint32_t t0 = HAL_GetTick();
    while (__HAL_RCC_GET_FLAG(RCC_FLAG_LSERDY) == RESET && (uint32_t)(HAL_GetTick() - t0) < RTC_LSE_WAIT_MS) { }

    RCC_PeriphCLKInitTypeDef clk = { 0 };
    clk.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_LSERDY) != RESET) {
        clk.RTCClockSelection   = RCC_RTCCLKSOURCE_LSE;
        s_hrtc.Init.SynchPrediv = RTC_PREDIV_S_LSE;
    } else {
        __HAL_RCC_LSE_CONFIG(RCC_LSE_OFF);
        RCC_OscInitTypeDef osc = { 0 };
        osc.OscillatorType = RCC_OSCILLATORTYPE_LSI;
        osc.LSIState       = RCC_LSI_ON;
        osc.PLL.PLLState   = RCC_PLL_NONE;              /* leave the system PLL alone / 不动系统 PLL */
        if (HAL_RCC_OscConfig(&osc) != HAL_OK) return -1;   /* waits LSIRDY, 2 ms timeout / 等待 LSIRDY，超时 2 ms */
        clk.RTCClockSelection   = RCC_RTCCLKSOURCE_LSI; /* LSI ~32 kHz / LSI 约 32 kHz */
        s_hrtc.Init.SynchPrediv = RTC_PREDIV_S_LSI;
    }
    /* Note: RTCSEL can be written only once after a backup-domain reset.
     * HAL_RCCEx_PeriphCLKConfig therefore resets the backup domain itself if
     * RTCSEL already holds a different source (only possible here if an
     * earlier init was cut short before the calendar was set).
     * 注意：备份域复位后 RTCSEL 只能写一次。因此若 RTCSEL 已是另一个时钟源，
     * HAL_RCCEx_PeriphCLKConfig 会自行复位备份域（在这里只有当以前的初始化在设置
     * 日历之前被中断时才可能发生）。 */
    if (HAL_RCCEx_PeriphCLKConfig(&clk) != HAL_OK) return -1;
    __HAL_RCC_RTC_ENABLE();

    /* Calendar not initialised: HAL_RTC_Init writes FMT (24 h) and PRER in
     * INIT mode; then the default date 2026-01-01 (Thursday) 00:00:00.
     * Each HAL set call leaves INIT mode with a shadow-register resync.
     * 日历未初始化：HAL_RTC_Init 在 INIT 模式下写入 FMT（24 小时制）和 PRER；然后设置
     * 默认日期 2026-01-01（星期四）00:00:00。每个 HAL 设置函数在退出 INIT 模式时都会
     * 重新同步影子寄存器。 */
    if (HAL_RTC_Init(&s_hrtc) != HAL_OK) return -1;
    RTC_TimeTypeDef tm = { 0 };                         /* 00:00:00 */
    tm.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
    tm.StoreOperation = RTC_STOREOPERATION_RESET;
    RTC_DateTypeDef dt = { 0 };
    dt.WeekDay = RTC_WEEKDAY_THURSDAY;
    dt.Month   = RTC_MONTH_JANUARY;
    dt.Date    = 1u;
    dt.Year    = 26u;
    if (HAL_RTC_SetTime(&s_hrtc, &tm, RTC_FORMAT_BIN) != HAL_OK) return -1;
    if (HAL_RTC_SetDate(&s_hrtc, &dt, RTC_FORMAT_BIN) != HAL_OK) return -1;
    return rtc_using_lsi();
}

/* Read the calendar. HAL requirement: HAL_RTC_GetTime first, then
 * HAL_RTC_GetDate -- reading SSR/TR locks DR until DR is read, which gives a
 * consistent pair (stm32f4xx_hal_rtc.c, HAL_RTC_GetTime @note).
 * 读取日历。HAL 的要求：先调用 HAL_RTC_GetTime，再调用 HAL_RTC_GetDate——读 SSR/TR
 * 会锁住 DR 直到读取 DR，这样得到一致的一对值（stm32f4xx_hal_rtc.c，HAL_RTC_GetTime
 * 的 @note）。 */
void rtc_get(rtc_time_t *t)
{
    RTC_TimeTypeDef tm;
    RTC_DateTypeDef dt;
    (void)HAL_RTC_GetTime(&s_hrtc, &tm, RTC_FORMAT_BIN);
    (void)HAL_RTC_GetDate(&s_hrtc, &dt, RTC_FORMAT_BIN);
    t->hour    = tm.Hours;
    t->min     = tm.Minutes;
    t->sec     = tm.Seconds;
    t->year    = (uint16_t)(2000u + dt.Year);
    t->weekday = dt.WeekDay;
    t->month   = dt.Month;
    t->day     = dt.Date;
}

/* Set date and time (console command or the UI clock screen). The caller's
 * weekday is used as-is (1..7); 0 is replaced by 1 because WDU = 0 is forbidden.
 * HAL_RTC_SetTime / SetDate each run their own INIT-mode session and resync
 * the shadow registers on exit, so rtc_get() right after sees the new time.
 * 设置日期和时间（来自控制台命令或 UI 时钟界面）。调用者给出的
 * 星期按原样使用（1..7）；0 会被替换为 1，因为禁止 WDU = 0。
 * HAL_RTC_SetTime / SetDate 各自进入一次 INIT 模式，并在退出时重新同步影子寄存器，
 * 因此紧接着调用 rtc_get() 就能看到新时间。 */
void rtc_set(const rtc_time_t *t)
{
    RTC_TimeTypeDef tm = { 0 };
    tm.Hours          = t->hour;
    tm.Minutes        = t->min;
    tm.Seconds        = t->sec;
    tm.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
    tm.StoreOperation = RTC_STOREOPERATION_RESET;
    RTC_DateTypeDef dt = { 0 };
    dt.WeekDay = (uint8_t)(t->weekday ? t->weekday : 1u);
    dt.Month   = t->month;
    dt.Date    = t->day;
    dt.Year    = (uint8_t)(t->year % 100u);
    (void)HAL_RTC_SetTime(&s_hrtc, &tm, RTC_FORMAT_BIN);
    (void)HAL_RTC_SetDate(&s_hrtc, &dt, RTC_FORMAT_BIN);
}

/* Seconds since 2000-01-01 00:00:00 (valid 2000..2099; every 4th year is a
 * leap year, which is right for this range). Handy for time differences.
 * 自 2000-01-01 00:00:00 起的秒数（适用于 2000..2099；每 4 年一个闰年，
 * 在此范围内是正确的）。便于计算时间差。 */
uint32_t rtc_seconds(void)
{
    static const uint16_t cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    rtc_time_t t;
    rtc_get(&t);
    uint32_t y = t.year - 2000u;
    /* (y + 3) / 4 = leap days in the years before y (2000 itself was a leap year) */
    /* (y + 3) / 4 = y 之前各年中的闰日数（2000 年本身是闰年） */
    uint32_t days = y * 365u + (y + 3u) / 4u + cum[(t.month - 1u) % 12u] + t.day - 1u;
    if (t.month > 2u && (y % 4u) == 0u) days++;
    return ((days * 24u + t.hour) * 60u + t.min) * 60u + t.sec;
}

/* Arm the periodic wake-up timer: an interrupt every `seconds` (1..65536,
 * larger values are clamped). seconds = 0 only stops it. The interrupt just
 * wakes the CPU (WFI/stop); the application checks the time itself afterwards.
 * HAL_RTCEx_SetWakeUpTimer_IT sets WUTR = seconds - 1 on ck_spre (1 Hz),
 * clears WUTF and enables EXTI line 22 (rising edge) + WUTIE + WUTE; the
 * NVIC part is ours.
 * 启动周期性唤醒定时器：每 `seconds` 秒（1..65536，更大的值会被限幅）产生一次中断。
 * seconds = 0 时只停止定时器。中断只负责唤醒 CPU（WFI/stop）；
 * 之后由应用自己检查时间。HAL_RTCEx_SetWakeUpTimer_IT 在 ck_spre（1 Hz）上设置
 * WUTR = seconds - 1，清除 WUTF，并使能 EXTI line 22（上升沿）+ WUTIE + WUTE；
 * NVIC 部分由我们负责。 */
void rtc_set_wakeup(uint32_t seconds)
{
    (void)HAL_RTCEx_DeactivateWakeUpTimer(&s_hrtc);     /* WUTE = WUTIE = 0, waits WUTWF / WUTE = WUTIE = 0，等待 WUTWF */
    if (seconds) {
        if (seconds > 65536u) seconds = 65536u;         /* WUTR is 16 bits / WUTR 为 16 位 */
        (void)HAL_RTCEx_SetWakeUpTimer_IT(&s_hrtc, seconds - 1u, RTC_WAKEUPCLOCK_CK_SPRE_16BITS);
        HAL_NVIC_SetPriority(RTC_WKUP_IRQn, RTC_WKUP_PRIO, 0);
        HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);
    }
}

/* HAL_RTCEx_WakeUpTimerIRQHandler clears the EXTI line 22 pending bit and
 * WUTF (both needed, or the interrupt fires again at once and the CPU never
 * sleeps), then calls the callback below.
 * HAL_RTCEx_WakeUpTimerIRQHandler 清除 EXTI line 22 挂起位和 WUTF（两者都必须清除，
 * 否则中断会立即再次触发，CPU 永远无法休眠），然后调用下面的回调。 */
void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&s_hrtc);
}

/* The only definition of this global HAL callback in the firmware (the HAL's
 * is weak). This interrupt is what wakes the CPU from STOP, so it re-syncs the
 * shadow registers before the app reads the time (vt_update()). Skipped while
 * the main loop is inside a HAL RTC call (handle locked): that call is then
 * in INIT mode or holds the write-protection unlock, and the resync would
 * disturb it (its own exit from INIT mode resyncs anyway). Waking from STOP
 * always happens with the main loop at WFI, never inside such a call.
 * 固件中这个全局 HAL 回调的唯一定义（HAL 中的是弱定义）。正是这个中断把 CPU 从 STOP
 * 中唤醒，因此它会在应用读取时间（vt_update()）之前重新同步影子寄存器。当主循环正处于
 * HAL RTC 调用中（句柄已加锁）时跳过：此时该调用处于 INIT 模式或持有写保护解锁，
 * 重新同步会干扰它（它自己退出 INIT 模式时也会同步）。从 STOP 唤醒时主循环总是停在
 * WFI，不会处于这类调用之中。 */
void HAL_RTCEx_WakeUpTimerEventCallback(RTC_HandleTypeDef *hrtc)
{
    if (hrtc->Lock != HAL_LOCKED) wait_sync_isr();
}
