/* periph.c -- see periph.h
 *
 * Small on-chip peripherals, all polled from the main loop (no interrupts),
 * driven through the STM32Cube HAL (stm32f4xx_hal_adc.c, _tim.c, _gpio.c):
 *   ADC1     battery voltage (PC2, IN12) and headset-button sense
 *            (PCB: PC3 IN13, DISC1: PB0 IN8); single conversion, blocking ~25 us.
 *   Encoder  rotary encoder in hardware quadrature mode on ENC_TIM
 *            (PCB: TIM4 PD12/PD13 AF2, DISC1: TIM1 PE9/PE11 AF1), push switch as GPIO.
 *   TIM3     CH4 PWM on PB1 (AF2) for the vibration motor driver, 20 kHz.
 *   LED      RGB status LED on three plain GPIOs (1 = on, as used by the app).
 *
 * HINT: to move the encoder to another timer, change ENC_TIM/ENC_AF/pins in
 * board.h AND the RCC enable plus ENC_GPIO_AF in this file; the timer must
 * have CH1+CH2 (encoder inputs only work on channels 1 and 2).
 *
 * periph.c —— 参见 periph.h
 *
 * 小型片上外设，全部在主循环中轮询（不使用中断），通过 STM32Cube HAL 驱动
 * （stm32f4xx_hal_adc.c、_tim.c、_gpio.c）：
 *   ADC1     电池电压（PC2，IN12）与耳机按键检测
 *            （PCB：PC3 IN13，DISC1：PB0 IN8）；单次转换，阻塞约 25 us。
 *   Encoder  旋转编码器（encoder），在 ENC_TIM 上使用硬件正交（quadrature）模式
 *            （PCB：TIM4 PD12/PD13 AF2，DISC1：TIM1 PE9/PE11 AF1），按键作为 GPIO。
 *   TIM3     PB1（AF2）上的 CH4 PWM，用于振动马达驱动，20 kHz。
 *   LED      三个普通 GPIO 上的 RGB 状态灯（应用中 1 = 亮）。
 *
 * 提示：要把编码器换到另一个定时器，需修改 board.h 中的 ENC_TIM/ENC_AF/引脚，
 * 同时修改本文件中的 RCC 使能和 ENC_GPIO_AF；该定时器必须有 CH1+CH2
 * （编码器输入只能用通道 1 和 2）。
 */
#include "periph.h"
#include "board.h"

#ifndef ENC_COUNTS_PER_DETENT
#define ENC_COUNTS_PER_DETENT 4      /* EC11: 4 edges per click; some encoders need 2 / EC11：每格 4 个边沿；有些编码器需要 2 */
#endif

/* HAL alternate-function constant for the encoder pins (board.h's ENC_AF is a
 * bare number; the check keeps both in step).
 * 编码器引脚的 HAL 复用功能常量（board.h 中的 ENC_AF 是裸数字；下面的检查保证两者一致）。 */
#if BOARD_DISCOVERY
#define ENC_GPIO_AF  GPIO_AF1_TIM1
#else
#define ENC_GPIO_AF  GPIO_AF2_TIM4
#endif
_Static_assert(ENC_GPIO_AF == ENC_AF, "ENC_GPIO_AF must match ENC_AF in board.h");

/* HAL handles: the only driver state besides the encoder bookkeeping.
 * Instance is set statically so a call before its *_init() touches the
 * (unclocked, write-ignoring) peripheral as before instead of address 0.
 * HAL 句柄：除编码器记账变量外驱动唯一的状态。Instance 静态赋值，这样在对应的 *_init()
 * 之前调用时会像以前一样访问（未开时钟、忽略写入的）外设，而不是地址 0。 */
static ADC_HandleTypeDef s_hadc     = { .Instance = ADC1 };
static TIM_HandleTypeDef s_htim_enc = { .Instance = ENC_TIM };
static TIM_HandleTypeDef s_htim_vib = { .Instance = TIM3 };

/* Configure one pin with HAL_GPIO_Init (speed medium = the old gpio.c default).
 * 用 HAL_GPIO_Init 配置一个引脚（中速 = 旧 gpio.c 的默认值）。 */
static void pin_init(GPIO_TypeDef *port, uint16_t mask, uint32_t mode, uint32_t pull, uint32_t af)
{
    GPIO_InitTypeDef g = { 0 };
    g.Pin       = mask;
    g.Mode      = mode;
    g.Pull      = pull;
    g.Speed     = GPIO_SPEED_FREQ_MEDIUM;
    g.Alternate = af;
    HAL_GPIO_Init(port, &g);
}

/* ---------------- ADC1 (RM0090 section 13) ------------------------------ */
#define ADC_TIMEOUT_MS 2u            /* conversion takes ~23 us / 一次转换约 23 us */

/* One-time setup: PCLK2 / 4 = 21 MHz, 12 bit, right aligned, single
 * conversion, software start, then ADON (__HAL_ADC_ENABLE) as before. The
 * sample time (480 cycles, for the high-impedance 100k/100k battery divider)
 * is set per conversion in adc_read_mv() by HAL_ADC_ConfigChannel.
 * 一次性设置：PCLK2 / 4 = 21 MHz，12 位，右对齐，单次转换，软件触发，然后像以前一样
 * 置 ADON（__HAL_ADC_ENABLE）。采样时间（480 个周期，适用于高阻的 100k/100k 电池分压器）
 * 在 adc_read_mv() 中每次转换时由 HAL_ADC_ConfigChannel 设置。 */
void adc_init(void)
{
    __HAL_RCC_ADC1_CLK_ENABLE();
    pin_init(AB_GPIO_PORT(PIN_VBAT_SENSE), AB_GPIO_MASK(PIN_VBAT_SENSE), GPIO_MODE_ANALOG, GPIO_NOPULL, 0);
    pin_init(AB_GPIO_PORT(PIN_HS_BTN_SENSE), AB_GPIO_MASK(PIN_HS_BTN_SENSE), GPIO_MODE_ANALOG, GPIO_NOPULL, 0);

    s_hadc.Instance                   = ADC1;
    s_hadc.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV4;   /* 84 / 4 = 21 MHz */
    s_hadc.Init.Resolution            = ADC_RESOLUTION_12B;
    s_hadc.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    s_hadc.Init.ScanConvMode          = DISABLE;
    s_hadc.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
    s_hadc.Init.ContinuousConvMode    = DISABLE;
    s_hadc.Init.NbrOfConversion       = 1;
    s_hadc.Init.DiscontinuousConvMode = DISABLE;
    s_hadc.Init.NbrOfDiscConversion   = 1;
    s_hadc.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    s_hadc.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
    s_hadc.Init.DMAContinuousRequests = DISABLE;
    (void)HAL_ADC_Init(&s_hadc);
    __HAL_ADC_ENABLE(&s_hadc);                           /* ADON now, so HAL_ADC_Start skips its stabilisation wait / 现在就置 ADON，HAL_ADC_Start 就不必再等待稳定 */
}

/* Convert channel `ch` once and return millivolts at the PIN (not the battery:
 * the caller multiplies by VBAT_DIVIDER). Blocking: (480 + 12) cycles at 21 MHz
 * = ~23 us plus a few us of HAL overhead. Assumes VREF+ = 3.3 V. If EOC never
 * comes (ADC not initialised) HAL_ADC_PollForConversion gives up after 2 ms
 * and the stale data register is returned, as before. Board channel numbers
 * (ADC_CH_xxx) equal the HAL's ADC_CHANNEL_n values.
 * 对通道 `ch` 转换一次，返回引脚处的毫伏数（不是电池电压：调用者要乘以 VBAT_DIVIDER）。
 * 阻塞：21 MHz 下 (480 + 12) 个周期 = 约 23 us，另加几 us 的 HAL 开销。假定 VREF+ = 3.3 V。
 * 若 EOC 始终不到来（ADC 未初始化），HAL_ADC_PollForConversion 在 2 ms 后放弃，
 * 与以前一样返回过时的数据寄存器值。板级通道号（ADC_CH_xxx）与 HAL 的 ADC_CHANNEL_n 值相同。 */
uint32_t adc_read_mv(uint32_t ch)
{
    ADC_ChannelConfTypeDef c = { 0 };
    c.Channel      = ch;
    c.Rank         = 1;                                  /* SQ1 = ch, 1 conversion / SQ1 = ch，1 次转换 */
    c.SamplingTime = ADC_SAMPLETIME_480CYCLES;           /* high-impedance dividers / 高阻分压器 */
    (void)HAL_ADC_ConfigChannel(&s_hadc, &c);
    (void)HAL_ADC_Start(&s_hadc);
    (void)HAL_ADC_PollForConversion(&s_hadc, ADC_TIMEOUT_MS);   /* clears EOC on success / 成功时清除 EOC */
    return (HAL_ADC_GetValue(&s_hadc) & 0xFFFu) * 3300u / 4095u;
}

/* ---------------- Encoder (RM0090 18.3.16) ------------------------------ */
/* 旋转编码器 */
static uint16_t s_enc_last;                              /* CNT at the previous encoder_delta() / 上一次 encoder_delta() 时的 CNT */
static int32_t  s_enc_rem;                               /* counts not yet worth a full detent / 尚不足一整格的计数 */

/* The timer counts the quadrature edges by itself, so no step is ever lost
 * even if the main loop is slow; encoder_delta() just reads the difference.
 * 定时器自行对正交边沿计数，因此即使主循环很慢也不会丢步；encoder_delta() 只读取差值。 */
void encoder_init(void)
{
#if BOARD_DISCOVERY
    __HAL_RCC_TIM1_CLK_ENABLE();
#else
    __HAL_RCC_TIM4_CLK_ENABLE();
#endif
    pin_init(AB_GPIO_PORT(PIN_ENC_A), AB_GPIO_MASK(PIN_ENC_A), GPIO_MODE_AF_PP, GPIO_PULLUP, ENC_GPIO_AF);
    pin_init(AB_GPIO_PORT(PIN_ENC_B), AB_GPIO_MASK(PIN_ENC_B), GPIO_MODE_AF_PP, GPIO_PULLUP, ENC_GPIO_AF);
    pin_init(AB_GPIO_PORT(PIN_ENC_SW), AB_GPIO_MASK(PIN_ENC_SW), GPIO_MODE_INPUT, GPIO_PULLUP, 0);

    s_htim_enc.Instance               = ENC_TIM;
    s_htim_enc.Init.Prescaler         = 0;
    s_htim_enc.Init.CounterMode       = TIM_COUNTERMODE_UP;
    s_htim_enc.Init.Period            = 0xFFFF;          /* full 16-bit range, wraps / 完整 16 位范围，会回绕 */
    s_htim_enc.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;   /* fDTS = timer clock / fDTS = 定时器时钟 */
    s_htim_enc.Init.RepetitionCounter = 0;
    s_htim_enc.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;

    /* Encoder mode 3 (TI12): count both edges of both inputs. IC1 <- TI1,
     * IC2 <- TI2, rising polarity (swap A/B to reverse direction).
     * ICxF = 0xF: fDTS/32, N = 8. That is only ~3 us (TIM4, 84 MHz) or ~1.5 us
     * (TIM1, 168 MHz): it removes glitches, not contact bounce. Bounce cancels
     * out in the signed count (+1/-1) and the 4-counts-per-detent division in
     * encoder_delta().
     * 编码器模式 3（TI12）：对两路输入的双边沿计数。IC1 <- TI1，IC2 <- TI2，上升沿极性
     * （交换 A/B 可反转方向）。ICxF = 0xF：fDTS/32，N = 8。这只有约 3 us（TIM4，84 MHz）
     * 或约 1.5 us（TIM1，168 MHz）：它能去除毛刺，但不能消除触点抖动。抖动在有符号计数
     * （+1/-1）以及 encoder_delta() 中每格 4 计数的除法里会相互抵消。 */
    TIM_Encoder_InitTypeDef e = { 0 };
    e.EncoderMode  = TIM_ENCODERMODE_TI12;
    e.IC1Polarity  = TIM_ICPOLARITY_RISING;
    e.IC1Selection = TIM_ICSELECTION_DIRECTTI;
    e.IC1Prescaler = TIM_ICPSC_DIV1;
    e.IC1Filter    = 0xFu;                               /* max filter / 最大滤波 */
    e.IC2Polarity  = TIM_ICPOLARITY_RISING;
    e.IC2Selection = TIM_ICSELECTION_DIRECTTI;
    e.IC2Prescaler = TIM_ICPSC_DIV1;
    e.IC2Filter    = 0xFu;
    (void)HAL_TIM_Encoder_Init(&s_htim_enc, &e);         /* ends with an update event: CNT = 0 / 以更新事件结束：CNT = 0 */
    /* Also sets CC1E/CC2E (capture enable); counting does not depend on them.
     * 同时会置位 CC1E/CC2E（捕获使能）；计数并不依赖它们。 */
    (void)HAL_TIM_Encoder_Start(&s_htim_enc, TIM_CHANNEL_ALL);
    s_enc_last = 0;
}

/* Whole detents turned since the last call (+ = clockwise with A/B as wired).
 * The int16_t cast makes CNT wrap-around (0xFFFF -> 0) come out right as long
 * as fewer than 32768 counts pass between calls.
 * 自上次调用以来转过的整格数（按现有 A/B 接线，+ = 顺时针）。只要两次调用之间
 * 少于 32768 个计数，int16_t 强制转换就能正确处理 CNT 回绕（0xFFFF -> 0）。 */
int32_t encoder_delta(void)
{
    uint16_t now = (uint16_t)__HAL_TIM_GET_COUNTER(&s_htim_enc);
    s_enc_rem += (int16_t)(now - s_enc_last);
    s_enc_last = now;
    int32_t det = s_enc_rem / ENC_COUNTS_PER_DETENT;
    s_enc_rem -= det * ENC_COUNTS_PER_DETENT;            /* keep the remainder (with sign) / 保留余数（带符号） */
    return det;
}

/* ---------------- Vibration PWM: TIM3 CH4 ------------------------------- */
/* 振动 PWM：TIM3 CH4 */
#define VIB_ARR ((TIM_APB1_HZ / 20000u) - 1u)            /* 20 kHz: inaudible / 20 kHz：人耳听不到 */
                                                         /* 84 MHz / 20 kHz = 4200 -> ARR 4199 */

/* PB1 drives the gate of Q1 (AO3400 MOSFET), which switches the coin motor.
 * HAL_TIM_PWM_Init: PSC 0 (84 MHz), ARR with preload (ARPE), update event
 * loads both. HAL_TIM_PWM_ConfigChannel: PWM mode 1, CCR4 = 0 (motor off),
 * OC4PE preload, active high. HAL_TIM_PWM_Start: CC4E + counter on.
 * PB1 驱动 Q1（AO3400 MOSFET）的栅极，由它开关扁平振动马达。
 * HAL_TIM_PWM_Init：PSC 0（84 MHz），ARR 带预装载（ARPE），更新事件同时装载两者。
 * HAL_TIM_PWM_ConfigChannel：PWM 模式 1，CCR4 = 0（马达关闭），OC4PE 预装载，高电平有效。
 * HAL_TIM_PWM_Start：CC4E + 启动计数器。 */
void vib_pwm_init(void)
{
    __HAL_RCC_TIM3_CLK_ENABLE();
    pin_init(AB_GPIO_PORT(PIN_VIB_PWM), AB_GPIO_MASK(PIN_VIB_PWM), GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_AF2_TIM3);

    s_htim_vib.Instance               = TIM3;
    s_htim_vib.Init.Prescaler         = 0;               /* timer clock 84 MHz, no prescale / 定时器时钟 84 MHz，不分频 */
    s_htim_vib.Init.CounterMode       = TIM_COUNTERMODE_UP;
    s_htim_vib.Init.Period            = VIB_ARR;
    s_htim_vib.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    s_htim_vib.Init.RepetitionCounter = 0;
    s_htim_vib.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    (void)HAL_TIM_PWM_Init(&s_htim_vib);

    TIM_OC_InitTypeDef oc = { 0 };
    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.Pulse      = 0;                                   /* motor off / 马达关闭 */
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;                 /* output active high / 输出高电平有效 */
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    (void)HAL_TIM_PWM_ConfigChannel(&s_htim_vib, &oc, TIM_CHANNEL_4);
    (void)HAL_TIM_PWM_Start(&s_htim_vib, TIM_CHANNEL_4);
}

/* Duty cycle 0..100 %. CCR4 = ARR + 1 at 100 % keeps the output always high
 * (PWM mode 1 output is high while CNT < CCR4). Takes effect at the next period.
 * 占空比 0..100 %。100 % 时 CCR4 = ARR + 1，使输出始终为高（PWM 模式 1 在 CNT < CCR4
 * 时输出高）。在下一个周期生效。 */
void vib_pwm_set(uint32_t pct)
{
    if (pct > 100u) pct = 100u;
    __HAL_TIM_SET_COMPARE(&s_htim_vib, TIM_CHANNEL_4, (VIB_ARR + 1u) * pct / 100u);
}

/* ---------------- LED ---------------------------------------------------- */
/* Outputs start low (off), then push-pull.
 * 输出先置低（灭），再配置为推挽。 */
void led_init(void)
{
    led_set(0, 0, 0);
    pin_init(AB_GPIO_PORT(PIN_LED_R), AB_GPIO_MASK(PIN_LED_R), GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
    pin_init(AB_GPIO_PORT(PIN_LED_G), AB_GPIO_MASK(PIN_LED_G), GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
    pin_init(AB_GPIO_PORT(PIN_LED_B), AB_GPIO_MASK(PIN_LED_B), GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, 0);
}

/* Each argument 0/1 = pin level (no PWM dimming).
 * 每个参数 0/1 = 引脚电平（不做 PWM 调光）。 */
void led_set(int r, int g, int b)
{
    HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_LED_R), AB_GPIO_MASK(PIN_LED_R), r ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_LED_G), AB_GPIO_MASK(PIN_LED_G), g ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_LED_B), AB_GPIO_MASK(PIN_LED_B), b ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
