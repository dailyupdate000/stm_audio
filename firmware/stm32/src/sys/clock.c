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
 * Main-loop context only; the busy-waits below take microseconds.
 * 调用者：
 *   clock_init()：启动时由 board_init() 调用，每次从 STOP 模式唤醒后再次调用
 *   （STOP 模式会关闭 PLL，使内核运行在 HSI 上）。
 *   clock_set_audio_rate()：输出路由/采样率改变时由 i2s_audio 驱动调用。I2S2（codec）
 *   和 I2S3（蓝牙）共用 PLLI2S，因此二者始终运行在同一采样率。
 * 仅限主循环上下文调用；下面的忙等待耗时为微秒级。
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
 * by the 8 MHz HSE crystal. Order matters:
 *   1. HSE on, 2. voltage scale 1, 3. bus prescalers, 4. PLL on,
 *   5. flash wait states BEFORE the switch (else the core reads flash too
 *      fast and crashes), 6. switch SYSCLK to PLL.
 * Blocks forever if the crystal does not start (no timeout).
 * 把 SYSCLK 从 16 MHz HSI（复位默认值）切换到由 8 MHz HSE 晶振驱动的 168 MHz PLL。
 * 顺序很重要：
 *   1. 打开 HSE，2. 电压等级 1，3. 总线预分频器，4. 打开 PLL，
 *   5. 在切换"之前"设置闪存等待周期（否则内核读闪存过快会崩溃），
 *   6. 把 SYSCLK 切换到 PLL。
 * 如果晶振不起振则永久阻塞（没有超时）。
 */
void clock_init(void)
{
    /* FPU full access (CP10/CP11) before any float code runs
     * 在任何浮点代码运行之前开放 FPU 的完全访问权限（CP10/CP11） */
    SCB->CPACR |= (0xFu << 20);                     /* CPACR bits 23:20 = 0b1111 */

    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY)) { }

    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    /* Scale 1 for 168 MHz. PWR_CR_VOS is one bit (14) on the F407 and two bits
     * (15:14 = 0b11) on the F429; the CMSIS header of each chip defines the
     * right mask, so this one line is correct for both.
     * 168 MHz 需要电压等级 1。PWR_CR_VOS 在 F407 上是一位（14），在 F429 上是两位
     * （15:14 = 0b11）；各芯片的 CMSIS 头文件定义了正确的掩码，所以这一行对两者
     * 都正确。 */
    PWR->CR |= PWR_CR_VOS;

    /* AHB /1, APB1 /4 (max 42 MHz), APB2 /2 (max 84 MHz). Writing the whole
     * register also leaves SW = HSI (00) until the switch below.
     * AHB /1，APB1 /4（最高 42 MHz），APB2 /2（最高 84 MHz）。整体写入该寄存器
     * 还会使 SW 保持为 HSI（00），直到下面的切换。 */
    RCC->CFGR = RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2;

    /* VCO in = 8 MHz / M(8) = 1 MHz; VCO out = 1 MHz * N(336) = 336 MHz;
     * SYSCLK = 336 / P(2) = 168 MHz; USB/SDIO clock = 336 / Q(7) = 48 MHz.
     * PLLP field encoding: 0 -> /2, 1 -> /4, 2 -> /6, 3 -> /8.
     * VCO 输入 = 8 MHz / M(8) = 1 MHz；VCO 输出 = 1 MHz * N(336) = 336 MHz；
     * SYSCLK = 336 / P(2) = 168 MHz；USB/SDIO 时钟 = 336 / Q(7) = 48 MHz。
     * PLLP 字段编码：0 -> /2，1 -> /4，2 -> /6，3 -> /8。 */
    RCC->PLLCFGR = (8u << RCC_PLLCFGR_PLLM_Pos) | (336u << RCC_PLLCFGR_PLLN_Pos) |
                   (0u << RCC_PLLCFGR_PLLP_Pos) /* P=2 */ | RCC_PLLCFGR_PLLSRC_HSE |
                   (7u << RCC_PLLCFGR_PLLQ_Pos);
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) { }

    /* 5 wait states are required at 168 MHz / 2.7-3.6 V (RM0090 p. 81: Table 11
     * for the F407, Table 12 for the F429 -- both give 5 WS at 168 MHz).
     * Prefetch + instruction/data caches (ART accelerator) hide most of them.
     * 168 MHz / 2.7-3.6 V 时需要 5 个等待周期（RM0090 p. 81：F407 见 Table 11，
     * F429 见 Table 12——两者在 168 MHz 时都是 5 WS）。
     * 预取 + 指令/数据缓存（ART 加速器）可以掩盖其中大部分开销。 */
    FLASH->ACR = FLASH_ACR_LATENCY_5WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;

    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) { }

    /* Not SystemCoreClockUpdate(): that depends on HSE_VALUE in the RTE copy of
     * system_stm32f4xx.c (25 MHz by default). The PLL setting above is exact.
     * 不用 SystemCoreClockUpdate()：它依赖 RTE 中那份 system_stm32f4xx.c 里的
     * HSE_VALUE（默认 25 MHz）。上面的 PLL 设置是精确的。 */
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
 * Returns 0 on success, -1 if fs is not in the table (nothing changed then).
 * The I2S peripherals must be stopped by the caller first: PLLI2S is turned
 * off while its N/R are changed, so both I2S ports lose their clock briefly.
 * 按采样率 fs 重新配置 PLLI2S。
 *   输出 *i2sdiv、*odd：用于 SPIx->I2SPR 的值（I2SDIV 与 ODD 字段），由调用者
 *                       （i2s_audio 驱动）自行写入。
 * 成功返回 0；fs 不在表中时返回 -1（此时不做任何更改）。
 * 调用者必须先停止 I2S 外设：修改 N/R 时 PLLI2S 会被关闭，两个 I2S 端口都会短暂
 * 失去时钟。
 */
int clock_set_audio_rate(uint32_t fs, uint32_t *i2sdiv, uint32_t *odd)
{
    const i2s_clk_t *c = 0;
    for (unsigned i = 0; i < sizeof k_i2s_clk / sizeof k_i2s_clk[0]; i++)
        if (k_i2s_clk[i].fs == fs) c = &k_i2s_clk[i];
    if (!c) return -1;

    /* PLLI2SCFGR may only be written while PLLI2S is off (RM0090 6.3.23 F429,
     * 7.3.23 F407)
     * PLLI2SCFGR 只能在 PLLI2S 关闭时写入（RM0090 6.3.23 F429，7.3.23 F407） */
    RCC->CR &= ~RCC_CR_PLLI2SON;
    while (RCC->CR & RCC_CR_PLLI2SRDY) { }
    RCC->CFGR &= ~RCC_CFGR_I2SSRC;                  /* I2S clock = PLLI2S / I2S 时钟 = PLLI2S */
    /* N in bits 14:6, R in bits 30:28. The VCO input (1 MHz) comes from the
     * main PLL's M divider and source, which are already set by clock_init().
     * N 位于 bits 14:6，R 位于 bits 30:28。VCO 输入（1 MHz）来自主 PLL 的 M 分频器
     * 和时钟源，它们已由 clock_init() 设置好。 */
    uint32_t cfg = (c->n << RCC_PLLI2SCFGR_PLLI2SN_Pos) | (c->r << RCC_PLLI2SCFGR_PLLI2SR_Pos);
#ifdef RCC_PLLI2SCFGR_PLLI2SQ_Pos
    /* STM32F429 only: bits 27:24 PLLI2SQ divide the same VCO for the SAI.
     * We do not use the SAI, but Q = 0 or 1 is a "wrong configuration"
     * (RM0090 6.3.23, p. 205), so keep it at 4, its reset value (register
     * reset value 0x2400 3000, p. 204). On the F407
     * these bits are reserved and the header has no PLLI2SQ macro.
     * 仅 STM32F429：bits 27:24 的 PLLI2SQ 对同一个 VCO 分频供 SAI 使用。
     * 我们不用 SAI，但 Q = 0 或 1 属于 "wrong configuration"（错误配置）
     * （RM0090 6.3.23，p. 205），因此保持为其复位值 4（寄存器复位值
     * 0x2400 3000，p. 204）。在 F407 上这些位是保留位，头文件中也没有 PLLI2SQ 宏。 */
    cfg |= 4u << RCC_PLLI2SCFGR_PLLI2SQ_Pos;
#endif
    RCC->PLLI2SCFGR = cfg;
    RCC->CR |= RCC_CR_PLLI2SON;
    while (!(RCC->CR & RCC_CR_PLLI2SRDY)) { }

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
