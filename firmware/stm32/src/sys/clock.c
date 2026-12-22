/*
 * clock.c -- system clock and audio clock (PLLI2S) setup.
 * RM0090 rev 23 has one RCC chapter per chip group, with the same registers
 * and bit positions for everything used here (PLLI2SQ excepted, see below):
 *   chapter 6 (p. 151) STM32F42xxx/43xxx  -> STM32F429VIT6 on the PCB
 *   chapter 7 (p. 214) STM32F405xx/07xx   -> STM32F407VGT6 on the Discovery board
 * HSE 8 MHz -> PLL M=8 (1 MHz VCO input).
 *   Main PLL : N=336, P=2 -> 168 MHz SYSCLK, Q=7 -> 48 MHz
 *   PLLI2S   : chosen per sample rate, see clock_set_audio_rate().
 *
 * Bus clocks after clock_init():
 *   HCLK  = 168 MHz (AHB /1)   - core, DMA, GPIO, SysTick
 *   PCLK1 =  42 MHz (APB1 /4)  - USART2, I2C1, SPI2/3 (I2S2/3); APB1 timers 84 MHz
 *   PCLK2 =  84 MHz (APB2 /2)  - USART1 (debug), SPI1 (SD card), ADC
 * These numbers are hard-coded in board/board.h (HCLK_HZ, PCLK1_HZ, ...);
 * change both places together.
 *
 * Callers:
 *   clock_init()           - board_init() at boot, and again after every
 *                            wake-up from STOP mode (STOP turns the PLL off
 *                            and leaves the core on HSI).
 *   clock_set_audio_rate() - i2s_audio driver when the route/sample rate
 *                            changes. Both I2S2 (codec) and I2S3 (Bluetooth)
 *                            share PLLI2S, so they always run at one rate.
 * Main-loop context only; the busy-waits below take microseconds.
 *
 * Why 168 MHz and not 180 MHz on the STM32F429: USB needs exactly 48 MHz
 * from the same VCO (VCO / Q). 336 MHz / 7 = 48 MHz works; at 180 MHz the VCO
 * is 360 MHz and 360 / 7.5 is not a valid Q. 168 MHz is also the F429's
 * maximum in voltage scale 1 WITHOUT over-drive (RM0090 3.5.1, p. 80), so the
 * over-drive switch-on sequence (PWR_CR ODEN/ODSWEN) is not needed.
 *
 * HINT: if the board has a different crystal, change PLLM so that
 *       HSE / M = 1 MHz (e.g. M=25 for 25 MHz); the PLLI2S table assumes a
 *       1 MHz VCO input and stays valid.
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
 */
void clock_init(void)
{
    /* FPU full access (CP10/CP11) before any float code runs */
    SCB->CPACR |= (0xFu << 20);                     /* CPACR bits 23:20 = 0b1111 */

    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY)) { }

    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    /* Scale 1 for 168 MHz. PWR_CR_VOS is one bit (14) on the F407 and two bits
     * (15:14 = 0b11) on the F429; the CMSIS header of each chip defines the
     * right mask, so this one line is correct for both. */
    PWR->CR |= PWR_CR_VOS;

    /* AHB /1, APB1 /4 (max 42 MHz), APB2 /2 (max 84 MHz). Writing the whole
     * register also leaves SW = HSI (00) until the switch below. */
    RCC->CFGR = RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2;

    /* VCO in = 8 MHz / M(8) = 1 MHz; VCO out = 1 MHz * N(336) = 336 MHz;
     * SYSCLK = 336 / P(2) = 168 MHz; USB/SDIO clock = 336 / Q(7) = 48 MHz.
     * PLLP field encoding: 0 -> /2, 1 -> /4, 2 -> /6, 3 -> /8. */
    RCC->PLLCFGR = (8u << RCC_PLLCFGR_PLLM_Pos) | (336u << RCC_PLLCFGR_PLLN_Pos) |
                   (0u << RCC_PLLCFGR_PLLP_Pos) /* P=2 */ | RCC_PLLCFGR_PLLSRC_HSE |
                   (7u << RCC_PLLCFGR_PLLQ_Pos);
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) { }

    /* 5 wait states are required at 168 MHz / 2.7-3.6 V (RM0090 p. 81: Table 11
     * for the F407, Table 12 for the F429 -- both give 5 WS at 168 MHz).
     * Prefetch + instruction/data caches (ART accelerator) hide most of them. */
    FLASH->ACR = FLASH_ACR_LATENCY_5WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;

    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) { }

    /* Not SystemCoreClockUpdate(): that depends on HSE_VALUE in the RTE copy of
     * system_stm32f4xx.c (25 MHz by default). The PLL setting above is exact. */
    SystemCoreClock = SYSCLK_HZ;
}

/* PLLI2S table from RM0090 Table 128, p. 904 (I2S with master clock output, 1 MHz VCO input).
 * fs = (1 MHz * N / R) / (256 * (2*DIV + ODD)) */
/* Worked example, 44.1 kHz: 271 MHz / 2 = 135.5 MHz I2SCLK;
 * 135.5 MHz / (256 * 12) = 44108 Hz (+0.02 %, inaudible).
 * The 256 is the MCLK = 256 * fs ratio used with MCKOE set. Rates not in
 * this table cannot be produced exactly and are resampled by the engine.
 * HINT: to add a rate, copy its row from RM0090 Table 128, p. 904 (MCLK enabled
 *       column); clock_audio_rate_supported() picks it up automatically. */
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
 */
int clock_set_audio_rate(uint32_t fs, uint32_t *i2sdiv, uint32_t *odd)
{
    const i2s_clk_t *c = 0;
    for (unsigned i = 0; i < sizeof k_i2s_clk / sizeof k_i2s_clk[0]; i++)
        if (k_i2s_clk[i].fs == fs) c = &k_i2s_clk[i];
    if (!c) return -1;

    /* PLLI2SCFGR may only be written while PLLI2S is off (RM0090 6.3.23 F429,
     * 7.3.23 F407) */
    RCC->CR &= ~RCC_CR_PLLI2SON;
    while (RCC->CR & RCC_CR_PLLI2SRDY) { }
    RCC->CFGR &= ~RCC_CFGR_I2SSRC;                  /* I2S clock = PLLI2S */
    /* N in bits 14:6, R in bits 30:28. The VCO input (1 MHz) comes from the
     * main PLL's M divider and source, which are already set by clock_init(). */
    uint32_t cfg = (c->n << RCC_PLLI2SCFGR_PLLI2SN_Pos) | (c->r << RCC_PLLI2SCFGR_PLLI2SR_Pos);
#ifdef RCC_PLLI2SCFGR_PLLI2SQ_Pos
    /* STM32F429 only: bits 27:24 PLLI2SQ divide the same VCO for the SAI.
     * We do not use the SAI, but Q = 0 or 1 is a "wrong configuration"
     * (RM0090 6.3.23, p. 205), so keep it at 4, its reset value (register
     * reset value 0x2400 3000, p. 204). On the F407
     * these bits are reserved and the header has no PLLI2SQ macro. */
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
 * to choose between the file's own rate and 44.1 kHz + resampling. */
int clock_audio_rate_supported(uint32_t fs)
{
    for (unsigned i = 0; i < sizeof k_i2s_clk / sizeof k_i2s_clk[0]; i++)
        if (k_i2s_clk[i].fs == fs) return 1;
    return 0;
}
