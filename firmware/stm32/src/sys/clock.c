/*
 * clock.c -- system clock and audio clock (PLLI2S) setup.
 * clock.c —— 系统时钟与音频时钟（PLLI2S）的配置。
 * RM0090 rev 23 has one RCC chapter per chip group, with the same registers
 * and bit positions for everything used here (PLLI2SQ excepted, see below):
 *   chapter 6 (p. 151) STM32F42xxx/43xxx  -> STM32F429VIT6 on the PCB
 *   chapter 7 (p. 214) STM32F405xx/07xx   -> STM32F407VGT6 on the Discovery board
 * RM0090 rev 23 为每个芯片系列单独设有一章 RCC，此处用到的所有寄存器与位位置都
 * 相同（PLLI2SQ 除外，见下文）：chapter 6（p. 151）STM32F42xxx/43xxx 对应 PCB 上的
 * STM32F429VIT6；chapter 7（p. 214）STM32F405xx/07xx 对应 Discovery 板上的
 * STM32F407VGT6。
 * HSE 8 MHz -> PLL M=8 (1 MHz VCO input).
 *   Main PLL : N=336, P=2 -> 168 MHz SYSCLK, Q=7 -> 48 MHz
 *   PLLI2S   : chosen per sample rate, see clock_set_audio_rate().
 * HSE 8 MHz -> PLL M=8（VCO 输入 1 MHz）。
 *   主 PLL：N=336，P=2 -> 168 MHz SYSCLK，Q=7 -> 48 MHz
 *   PLLI2S：按采样率选择，见 clock_set_audio_rate()。
 *
 * Bus clocks after clock_init():
 *   HCLK  = 168 MHz (AHB /1)   - core, DMA, GPIO, SysTick
 *   PCLK1 =  42 MHz (APB1 /4)  - USART2, I2C1, SPI2/3 (I2S2/3); APB1 timers 84 MHz
 *   PCLK2 =  84 MHz (APB2 /2)  - USART1 (debug), SPI1 (SD card), ADC
 * These numbers are hard-coded in board/board.h (HCLK_HZ, PCLK1_HZ, ...);
 * change both places together.
 * clock_init() 之后的总线时钟：
 *   HCLK  = 168 MHz（AHB /1）——内核、DMA、GPIO、SysTick
 *   PCLK1 =  42 MHz（APB1 /4）——USART2、I2C1、SPI2/3（I2S2/3）；APB1 定时器 84 MHz
 *   PCLK2 =  84 MHz（APB2 /2）——USART1（调试）、SPI1（SD 卡）、ADC
 * 这些数值在 board/board.h 中是写死的（HCLK_HZ、PCLK1_HZ……）；两处须同时修改。
 *
 * Callers:
 *   clock_init()           - board_init() at boot, and again after every
 *                            wake-up from STOP mode (STOP turns the PLL off
 *                            and leaves the core on HSI).
 *   clock_set_audio_rate() - i2s_audio driver when the route/sample rate
 *                            changes. Both I2S2 (codec) and I2S3 (Bluetooth)
 *                            share PLLI2S, so they always run at one rate.
 * Main-loop context only, interrupts enabled: the HAL waits below take
 * microseconds and their timeouts count HAL_GetTick() (SysTick). After STOP
 * SysTick runs from the 16 MHz HSI with the 168 MHz reload, so until the
 * switch a HAL "ms" lasts about 10.5 ms; that only lengthens the timeouts.
 * 调用者：
 *   clock_init()：启动时由 board_init() 调用，每次从 STOP 模式唤醒后再次调用
 *   （STOP 模式会关闭 PLL，使内核运行在 HSI 上）。
 *   clock_set_audio_rate()：输出路由/采样率改变时由 i2s_audio 驱动调用。I2S2（codec）
 *   和 I2S3（蓝牙）共用 PLLI2S，因此二者始终运行在同一采样率。
 * 仅限主循环上下文、且中断开启时调用：下面的 HAL 等待耗时为微秒级，其超时由
 * HAL_GetTick()（SysTick）计时。STOP 之后 SysTick 以 168 MHz 的重装载值运行在
 * 16 MHz HSI 上，因此在切换之前 HAL 的 "1 ms" 约为 10.5 ms；这只会让超时变长。
 *
 * Why 168 MHz and not 180 MHz on the STM32F429: USB needs exactly 48 MHz
 * from the same VCO (VCO / Q). 336 MHz / 7 = 48 MHz works; at 180 MHz the VCO
 * is 360 MHz and 360 / 7.5 is not a valid Q. 168 MHz is also the F429's
 * maximum in voltage scale 1 WITHOUT over-drive (RM0090 3.5.1, p. 80), so the
 * over-drive switch-on sequence (PWR_CR ODEN/ODSWEN) is not needed.
 * 为什么 STM32F429 上用 168 MHz 而不是 180 MHz：USB 需要从同一个 VCO 得到精确的
 * 48 MHz（VCO / Q）。336 MHz / 7 = 48 MHz 可行；180 MHz 时 VCO 为 360 MHz，而
 * 360 / 7.5 不是合法的 Q。168 MHz 也是 F429 在电压等级 1 且"不"开启 over-drive
 * 时的最高频率（RM0090 3.5.1，p. 80），因此无需 over-drive 开启流程
 * （PWR_CR ODEN/ODSWEN）。
 *
 * HINT: if the board has a different crystal, change PLLM so that
 *       HSE / M = 1 MHz (e.g. M=25 for 25 MHz); the PLLI2S table assumes a
 *       1 MHz VCO input and stays valid.
 * 提示：如果板子用的是其他晶振，请修改 PLLM 使 HSE / M = 1 MHz（例如 25 MHz 晶振用
 *       M=25）；PLLI2S 表假定 VCO 输入为 1 MHz，因此仍然有效。
 */
#include "clock.h"
#include "board.h"

/*
 * Switch SYSCLK from the 16 MHz HSI (reset default) to the 168 MHz PLL fed
 * by the 8 MHz HSE crystal, with the HAL (stm32f4xx_hal_rcc.c):
 *   1. power clock on + voltage scale 1 (__HAL_PWR_VOLTAGESCALING_CONFIG),
 *   2. HAL_RCC_OscConfig: HSE on, then main PLL configured and locked,
 *   3. HAL_RCC_ClockConfig: flash wait states raised BEFORE the switch (else
 *      the core reads flash too fast and crashes), AHB/APB prescalers, switch
 *      SYSCLK to PLL; it also updates SystemCoreClock and calls
 *      HAL_InitTick(uwTickPrio), so SysTick stays 1 kHz at its priority (6).
 * Prefetch + instruction/data caches are switched on by HAL_Init()
 * (PREFETCH_ENABLE etc. in stm32f4xx_hal_conf.h); FLASH_ACR keeps them in STOP.
 * The HAL waits with timeouts (HSE 100 ms, PLL 2 ms, switch 5 s) based on
 * HAL_GetTick(). This function retries each step until it succeeds, so like
 * before it blocks forever if the crystal does not start.
 * 用 HAL（stm32f4xx_hal_rcc.c）把 SYSCLK 从 16 MHz HSI（复位默认值）切换到由
 * 8 MHz HSE 晶振驱动的 168 MHz PLL：
 *   1. 打开电源接口时钟 + 电压等级 1（__HAL_PWR_VOLTAGESCALING_CONFIG），
 *   2. HAL_RCC_OscConfig：打开 HSE，然后配置主 PLL 并等待锁定，
 *   3. HAL_RCC_ClockConfig：在切换"之前"提高闪存等待周期（否则内核读闪存过快会
 *      崩溃），设置 AHB/APB 预分频器，把 SYSCLK 切换到 PLL；它还会更新
 *      SystemCoreClock 并调用 HAL_InitTick(uwTickPrio)，使 SysTick 保持 1 kHz 和
 *      原有优先级（6）。
 * 预取 + 指令/数据缓存由 HAL_Init() 打开（stm32f4xx_hal_conf.h 中的
 * PREFETCH_ENABLE 等）；FLASH_ACR 在 STOP 模式下保持不变。
 * HAL 基于 HAL_GetTick() 带超时等待（HSE 100 ms、PLL 2 ms、切换 5 s）。本函数对每一步
 * 都重试直到成功，因此与以前一样：如果晶振不起振则永久阻塞。
 */
void clock_init(void)
{
    /* FPU full access (CP10/CP11) before any float code runs. No HAL API for
     * SCB->CPACR, so the register is written directly.
     * 在任何浮点代码运行之前开放 FPU 的完全访问权限（CP10/CP11）。HAL 没有
     * SCB->CPACR 的接口，因此直接写寄存器。 */
    SCB->CPACR |= (0xFu << 20);                     /* CPACR bits 23:20 = 0b1111 */

    /* Scale 1 for 168 MHz. PWR_CR_VOS is one bit (14) on the F407 and two bits
     * (15:14 = 0b11) on the F429; PWR_REGULATOR_VOLTAGE_SCALE1 has the right
     * value for each chip (stm32f4xx_hal_pwr_ex.h).
     * 168 MHz 需要电压等级 1。PWR_CR_VOS 在 F407 上是一位（14），在 F429 上是两位
     * （15:14 = 0b11）；PWR_REGULATOR_VOLTAGE_SCALE1 对每种芯片都是正确的值
     * （stm32f4xx_hal_pwr_ex.h）。 */
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    /* VCO in = 8 MHz / M(8) = 1 MHz; VCO out = 1 MHz * N(336) = 336 MHz;
     * SYSCLK = 336 / P(2) = 168 MHz; USB/SDIO clock = 336 / Q(7) = 48 MHz.
     * VCO 输入 = 8 MHz / M(8) = 1 MHz；VCO 输出 = 1 MHz * N(336) = 336 MHz；
     * SYSCLK = 336 / P(2) = 168 MHz；USB/SDIO 时钟 = 336 / Q(7) = 48 MHz。 */
    RCC_OscInitTypeDef osc = {0};
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_ON;
    osc.PLL.PLLState   = RCC_PLL_ON;
    osc.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM       = 8u;
    osc.PLL.PLLN       = 336u;
    osc.PLL.PLLP       = RCC_PLLP_DIV2;
    osc.PLL.PLLQ       = 7u;
    while (HAL_RCC_OscConfig(&osc) != HAL_OK) { }   /* no crystal: wait forever (as before) / 晶振不起振：永久等待（与以前相同） */

    /* AHB /1, APB1 /4 (max 42 MHz), APB2 /2 (max 84 MHz).
     * 5 wait states are required at 168 MHz / 2.7-3.6 V (RM0090 p. 81: Table 11
     * for the F407, Table 12 for the F429 -- both give 5 WS at 168 MHz).
     * AHB /1，APB1 /4（最高 42 MHz），APB2 /2（最高 84 MHz）。
     * 168 MHz / 2.7-3.6 V 时需要 5 个等待周期（RM0090 p. 81：F407 见 Table 11，
     * F429 见 Table 12——两者在 168 MHz 时都是 5 WS）。 */
    RCC_ClkInitTypeDef clk = {0};
    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV4;
    clk.APB2CLKDivider = RCC_HCLK_DIV2;
    while (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5) != HAL_OK) { }

    /* HAL_RCC_ClockConfig has set SystemCoreClock from HAL_RCC_GetSysClockFreq(),
     * which uses HSE_VALUE = 8 MHz from stm32f4xx_hal_conf.h (not the RTE
     * system_stm32f4xx.c default of 25 MHz). Writing the exact value again
     * keeps it right even if HSE_VALUE were ever wrong (SysTick would then be
     * off, but every driver divider uses the board.h constants anyway).
     * HAL_RCC_ClockConfig 已根据 HAL_RCC_GetSysClockFreq() 设置了 SystemCoreClock，
     * 后者使用 stm32f4xx_hal_conf.h 中的 HSE_VALUE = 8 MHz（而不是 RTE 中
     * system_stm32f4xx.c 默认的 25 MHz）。这里再写一次精确值，即使 HSE_VALUE 将来
     * 配错也能保持正确（那时 SysTick 会偏，但各驱动的分频本来就用 board.h 中的常量）。 */
    SystemCoreClock = SYSCLK_HZ;
}

/* PLLI2S table from RM0090 Table 128, p. 904 (I2S with master clock output, 1 MHz VCO input).
 * fs = (1 MHz * N / R) / (256 * (2*DIV + ODD))
 * PLLI2S 表取自 RM0090 Table 128，p. 904（I2S 带主时钟输出，VCO 输入 1 MHz）。
 * fs = (1 MHz * N / R) / (256 * (2*DIV + ODD)) */
/* Worked example, 44.1 kHz: 271 MHz / 2 = 135.5 MHz I2SCLK;
 * 135.5 MHz / (256 * 12) = 44108 Hz (+0.02 %, inaudible).
 * The 256 is the MCLK = 256 * fs ratio used with MCKOE set. Rates not in
 * this table cannot be produced exactly and are resampled by the engine.
 * HINT: to add a rate, copy its row from RM0090 Table 128, p. 904 (MCLK enabled
 *       column); clock_audio_rate_supported() picks it up automatically.
 * 计算示例，44.1 kHz：271 MHz / 2 = 135.5 MHz I2SCLK；
 * 135.5 MHz / (256 * 12) = 44108 Hz（+0.02 %，听不出来）。
 * 256 是设置 MCKOE 时使用的 MCLK = 256 * fs 比例。不在此表中的采样率无法精确产生，
 * 由引擎进行重采样。
 * 提示：要增加一个采样率，从 RM0090 Table 128，p. 904（MCLK enabled 一列）复制
 *       对应行即可；clock_audio_rate_supported() 会自动识别。 */
typedef struct { uint32_t fs, n, r, div, odd; } i2s_clk_t;
static const i2s_clk_t k_i2s_clk[] = {
    {  8000u, 256u, 5u, 12u, 1u },
    { 16000u, 213u, 2u, 13u, 0u },
    { 22050u, 429u, 4u,  9u, 1u },
    { 32000u, 213u, 2u,  6u, 1u },
    { 44100u, 271u, 2u,  6u, 0u },
    { 48000u, 258u, 3u,  3u, 1u },
};

/*
 * Reprogram PLLI2S for sample rate fs.
 *   out *i2sdiv, *odd : values for SPIx->I2SPR (I2SDIV and ODD fields), which
 *                       the caller (i2s_audio driver) writes itself.
 * Returns 0 on success, -1 if fs is not in the table (nothing changed then)
 * or if PLLI2S did not stop / lock within the HAL timeout (2 ms,
 * PLLI2S_TIMEOUT_VALUE; the I2S then has no clock and the caller gives up).
 * The I2S peripherals must be stopped by the caller first: PLLI2S is turned
 * off while its N/R are changed, so both I2S ports lose their clock briefly.
 * 按采样率 fs 重新配置 PLLI2S。
 *   输出 *i2sdiv、*odd：用于 SPIx->I2SPR 的值（I2SDIV 与 ODD 字段），由调用者
 *                       （i2s_audio 驱动）自行写入。
 * 成功返回 0；fs 不在表中时返回 -1（此时不做任何更改）；PLLI2S 在 HAL 超时时间
 * （2 ms，PLLI2S_TIMEOUT_VALUE）内没有停止 / 锁定时也返回 -1（此时 I2S 没有时钟，
 * 调用者放弃）。
 * 调用者必须先停止 I2S 外设：修改 N/R 时 PLLI2S 会被关闭，两个 I2S 端口都会短暂
 * 失去时钟。
 */
int clock_set_audio_rate(uint32_t fs, uint32_t *i2sdiv, uint32_t *odd)
{
    const i2s_clk_t *c = 0;
    for (unsigned i = 0; i < sizeof k_i2s_clk / sizeof k_i2s_clk[0]; i++)
        if (k_i2s_clk[i].fs == fs) c = &k_i2s_clk[i];
    if (!c) return -1;

    /* I2S clock = PLLI2S (not the I2S_CKIN pin). HAL_RCCEx_PeriphCLKConfig
     * does not touch RCC_CFGR.I2SSRC on these chips, so select it here.
     * I2S 时钟 = PLLI2S（而不是 I2S_CKIN 引脚）。在这两种芯片上
     * HAL_RCCEx_PeriphCLKConfig 不会改 RCC_CFGR.I2SSRC，因此在这里选择。 */
    __HAL_RCC_I2S_CONFIG(RCC_I2SCLKSOURCE_PLLI2S);

    /* HAL_RCCEx_PeriphCLKConfig (stm32f4xx_hal_rcc_ex.c) turns PLLI2S off,
     * waits, writes PLLI2SCFGR (it may only be written while PLLI2S is off:
     * RM0090 6.3.23 F429, 7.3.23 F407), turns it on and waits for the lock.
     * N goes to bits 14:6, R to bits 30:28. The VCO input (1 MHz) comes from
     * the main PLL's M divider and source, which are already set by clock_init().
     * HAL_RCCEx_PeriphCLKConfig（stm32f4xx_hal_rcc_ex.c）关闭 PLLI2S、等待、写
     * PLLI2SCFGR（只能在 PLLI2S 关闭时写入：RM0090 6.3.23 F429，7.3.23 F407）、
     * 再打开并等待锁定。N 位于 bits 14:6，R 位于 bits 30:28。VCO 输入（1 MHz）来自
     * 主 PLL 的 M 分频器和时钟源，它们已由 clock_init() 设置好。 */
    RCC_PeriphCLKInitTypeDef pclk = {0};
    pclk.PLLI2S.PLLI2SN = c->n;
    pclk.PLLI2S.PLLI2SR = c->r;
#if defined(STM32F427xx) || defined(STM32F437xx) || defined(STM32F429xx) || defined(STM32F439xx)
    /* STM32F429 only: bits 27:24 PLLI2SQ divide the same VCO for the SAI.
     * We do not use the SAI, but Q = 0 or 1 is a "wrong configuration"
     * (RM0090 6.3.23, p. 205), so keep it at 4, its reset value (register
     * reset value 0x2400 3000, p. 204). The HAL's RCC_PERIPHCLK_I2S path on
     * this chip writes only N and R (__HAL_RCC_PLLI2S_CONFIG(N, R)), which
     * would leave Q = 0; RCC_PERIPHCLK_PLLI2S writes N, Q and R together
     * (__HAL_RCC_PLLI2S_SAICLK_CONFIG), so that selection is used here.
     * On the F407 these bits are reserved and the HAL struct has no PLLI2SQ.
     * 仅 STM32F429：bits 27:24 的 PLLI2SQ 对同一个 VCO 分频供 SAI 使用。
     * 我们不用 SAI，但 Q = 0 或 1 属于 "wrong configuration"（错误配置）
     * （RM0090 6.3.23，p. 205），因此保持为其复位值 4（寄存器复位值
     * 0x2400 3000，p. 204）。在这种芯片上 HAL 的 RCC_PERIPHCLK_I2S 路径只写 N 和 R
     * （__HAL_RCC_PLLI2S_CONFIG(N, R)），会使 Q = 0；RCC_PERIPHCLK_PLLI2S 会同时写
     * N、Q、R（__HAL_RCC_PLLI2S_SAICLK_CONFIG），所以这里用它。
     * 在 F407 上这些位是保留位，HAL 结构体中也没有 PLLI2SQ。 */
    pclk.PeriphClockSelection = RCC_PERIPHCLK_PLLI2S;
    pclk.PLLI2S.PLLI2SQ = 4u;
#else
    pclk.PeriphClockSelection = RCC_PERIPHCLK_I2S;
#endif
    if (HAL_RCCEx_PeriphCLKConfig(&pclk) != HAL_OK) return -1;

    *i2sdiv = c->div;
    *odd    = c->odd;
    return 0;
}

/* 1 if fs can be produced exactly by PLLI2S (no PLL change is made). Used
 * to choose between the file's own rate and 44.1 kHz + resampling.
 * 如果 PLLI2S 能精确产生 fs 则返回 1（不会修改 PLL）。用于在文件自身采样率与
 * 44.1 kHz + 重采样之间做选择。 */
int clock_audio_rate_supported(uint32_t fs)
{
    for (unsigned i = 0; i < sizeof k_i2s_clk / sizeof k_i2s_clk[0]; i++)
        if (k_i2s_clk[i].fs == fs) return 1;
    return 0;
}
