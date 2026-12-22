/* periph.c -- see periph.h
 *
 * Small on-chip peripherals, all polled from the main loop (no interrupts):
 *   ADC1     battery voltage (PC2, IN12) and headset-button sense
 *            (PCB: PC3 IN13, DISC1: PB0 IN8); single conversion, blocking ~25 us.
 *   Encoder  rotary encoder in hardware quadrature mode on ENC_TIM
 *            (PCB: TIM4 PD12/PD13 AF2, DISC1: TIM1 PE9/PE11 AF1), push switch as GPIO.
 *   TIM3     CH4 PWM on PB1 (AF2) for the vibration motor driver, 20 kHz.
 *   LED      RGB status LED on three plain GPIOs (1 = on, as used by the app).
 *
 * HINT: to move the encoder to another timer, change ENC_TIM/ENC_AF/pins in
 * board.h AND the RCC enable in encoder_init(); the timer must have CH1+CH2
 * (encoder inputs only work on channels 1 and 2).
 *
 * periph.c —— 参见 periph.h
 *
 * 小型片上外设，全部在主循环中轮询（不使用中断）：
 *   ADC1     电池电压（PC2，IN12）与耳机按键检测
 *            （PCB：PC3 IN13，DISC1：PB0 IN8）；单次转换，阻塞约 25 us。
 *   Encoder  旋转编码器（encoder），在 ENC_TIM 上使用硬件正交（quadrature）模式
 *            （PCB：TIM4 PD12/PD13 AF2，DISC1：TIM1 PE9/PE11 AF1），按键作为 GPIO。
 *   TIM3     PB1（AF2）上的 CH4 PWM，用于振动马达驱动，20 kHz。
 *   LED      三个普通 GPIO 上的 RGB 状态灯（应用中 1 = 亮）。
 *
 * 提示：要把编码器换到另一个定时器，需修改 board.h 中的 ENC_TIM/ENC_AF/引脚，
 * 同时修改 encoder_init() 中的 RCC 使能；该定时器必须有 CH1+CH2
 * （编码器输入只能用通道 1 和 2）。
 */
#include "periph.h"
#include "board.h"
#include "gpio.h"

#ifndef ENC_COUNTS_PER_DETENT
#define ENC_COUNTS_PER_DETENT 4      /* EC11: 4 edges per click; some encoders need 2 / EC11：每格 4 个边沿；有些编码器需要 2 */
#endif

/* ---------------- ADC1 (RM0090 section 13) ------------------------------ */
/* One-time setup. Sampling time is set to the maximum on every channel so the
 * high-impedance 100k/100k battery divider can charge the sample capacitor.
 * 一次性设置。所有通道的采样时间都设为最大值，使高阻的 100k/100k 电池分压器
 * 能够给采样电容充满电。 */
void adc_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    gpio_analog(PIN_VBAT_SENSE);
    gpio_analog(PIN_HS_BTN_SENSE);
    ADC->CCR = ADC_CCR_ADCPRE_0;                        /* PCLK2 / 4 = 21 MHz */
    ADC1->CR1 = 0;                                       /* 12-bit */
    ADC1->CR2 = ADC_CR2_ADON;                            /* on; single conv., right aligned / 开启；单次转换，右对齐 */
    /* SMPx fields are 3 bits per channel; 111 = 480 cycles.
     * SMPx 字段每通道 3 位；111 = 480 个周期。 */
    ADC1->SMPR1 = 0x07FFFFFFu;                           /* 480 cycles on ch 10..18: high-impedance dividers / 通道 10..18 为 480 周期：高阻分压器 */
    ADC1->SMPR2 = 0x3FFFFFFFu;                           /* 480 cycles on ch 0..9 / 通道 0..9 为 480 周期 */
}

/* Convert channel `ch` once and return millivolts at the PIN (not the battery:
 * the caller multiplies by VBAT_DIVIDER). Blocking: (480 + 12) cycles at 21 MHz
 * = ~23 us. Assumes VREF+ = 3.3 V. If EOC never comes (ADC not initialised)
 * the guard loop gives up and a stale value is returned.
 * 对通道 `ch` 转换一次，返回引脚处的毫伏数（不是电池电压：调用者要乘以 VBAT_DIVIDER）。
 * 阻塞：21 MHz 下 (480 + 12) 个周期 = 约 23 us。假定 VREF+ = 3.3 V。若 EOC 始终不到来
 * （ADC 未初始化），保护循环会放弃并返回一个过时的值。 */
uint32_t adc_read_mv(uint32_t ch)
{
    ADC1->SQR3 = ch;                                     /* SQ1 = ch; SQR1.L = 0 -> 1 conversion / SQ1 = ch；SQR1.L = 0 -> 1 次转换 */
    ADC1->CR2 |= ADC_CR2_SWSTART;
    for (uint32_t guard = 0; !(ADC1->SR & ADC_SR_EOC) && guard < 100000u; guard++) { }
    return (ADC1->DR & 0xFFFu) * 3300u / 4095u;          /* reading DR also clears EOC / 读取 DR 同时清除 EOC */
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
    RCC->APB2ENR |= RCC_APB2ENR_TIM1EN;
#else
    RCC->APB1ENR |= RCC_APB1ENR_TIM4EN;
#endif
    gpio_af(PIN_ENC_A, ENC_AF, GPIO_PULLUP);
    gpio_af(PIN_ENC_B, ENC_AF, GPIO_PULLUP);
    gpio_in(PIN_ENC_SW, GPIO_PULLUP);
    ENC_TIM->CR1 = 0;
    ENC_TIM->SMCR = 3u << TIM_SMCR_SMS_Pos;              /* encoder mode 3: count both edges of both inputs / 编码器模式 3：对两路输入的双边沿计数 */
    /* CC1S = CC2S = 01: IC1 <- TI1, IC2 <- TI2 (inputs). ICxF = 1111: fDTS/32, N = 8.
     * That is only ~3 us (TIM4, 84 MHz) or ~1.5 us (TIM1, 168 MHz): it removes
     * glitches, not contact bounce. Bounce cancels out in the signed count (+1/-1)
     * and the 4-counts-per-detent division in encoder_delta().
     * CC1S = CC2S = 01：IC1 <- TI1，IC2 <- TI2（输入）。ICxF = 1111：fDTS/32，N = 8。
     * 这只有约 3 us（TIM4，84 MHz）或约 1.5 us（TIM1，168 MHz）：它能去除毛刺，
     * 但不能消除触点抖动。抖动在有符号计数（+1/-1）以及 encoder_delta() 中
     * 每格 4 计数的除法里会相互抵消。 */
    ENC_TIM->CCMR1 = (1u << TIM_CCMR1_CC1S_Pos) | (1u << TIM_CCMR1_CC2S_Pos) |
                     (0xFu << TIM_CCMR1_IC1F_Pos) | (0xFu << TIM_CCMR1_IC2F_Pos);   /* max filter / 最大滤波 */
    ENC_TIM->CCER = 0;                                   /* swap A/B to reverse direction / 交换 A/B 可反转方向 */
    ENC_TIM->ARR = 0xFFFF;                               /* full 16-bit range, wraps / 完整 16 位范围，会回绕 */
    ENC_TIM->CNT = 0;
    ENC_TIM->CR1 = TIM_CR1_CEN;
    s_enc_last = 0;
}

/* Whole detents turned since the last call (+ = clockwise with A/B as wired).
 * The int16_t cast makes CNT wrap-around (0xFFFF -> 0) come out right as long
 * as fewer than 32768 counts pass between calls.
 * 自上次调用以来转过的整格数（按现有 A/B 接线，+ = 顺时针）。只要两次调用之间
 * 少于 32768 个计数，int16_t 强制转换就能正确处理 CNT 回绕（0xFFFF -> 0）。 */
int32_t encoder_delta(void)
{
    uint16_t now = (uint16_t)ENC_TIM->CNT;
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
 * PB1 驱动 Q1（AO3400 MOSFET）的栅极，由它开关扁平振动马达。 */
void vib_pwm_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    gpio_af(PIN_VIB_PWM, 2, 0);
    TIM3->PSC = 0;                                       /* timer clock 84 MHz, no prescale / 定时器时钟 84 MHz，不分频 */
    TIM3->ARR = VIB_ARR;
    TIM3->CCMR2 = (6u << TIM_CCMR2_OC4M_Pos) | TIM_CCMR2_OC4PE;   /* PWM mode 1 / PWM 模式 1 */
    TIM3->CCER = TIM_CCER_CC4E;                          /* output enabled, active high / 输出使能，高电平有效 */
    TIM3->CCR4 = 0;                                      /* motor off / 马达关闭 */
    TIM3->EGR = TIM_EGR_UG;                              /* load PSC/ARR/CCR preload now / 立即装载 PSC/ARR/CCR 预装载值 */
    TIM3->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
}

/* Duty cycle 0..100 %. CCR4 = ARR + 1 at 100 % keeps the output always high
 * (PWM mode 1 output is high while CNT < CCR4). Takes effect at the next period.
 * 占空比 0..100 %。100 % 时 CCR4 = ARR + 1，使输出始终为高（PWM 模式 1 在 CNT < CCR4
 * 时输出高）。在下一个周期生效。 */
void vib_pwm_set(uint32_t pct)
{
    if (pct > 100u) pct = 100u;
    TIM3->CCR4 = (VIB_ARR + 1u) * pct / 100u;
}

/* ---------------- LED ---------------------------------------------------- */
void led_init(void)
{
    gpio_out(PIN_LED_R, 0);                              /* 0 = GPIO_PP, push-pull / 0 = GPIO_PP，推挽 */
    gpio_out(PIN_LED_G, 0);
    gpio_out(PIN_LED_B, 0);
    led_set(0, 0, 0);
}

/* Each argument 0/1 = pin level (no PWM dimming).
 * 每个参数 0/1 = 引脚电平（不做 PWM 调光）。 */
void led_set(int r, int g, int b)
{
    gpio_write(PIN_LED_R, r);
    gpio_write(PIN_LED_G, g);
    gpio_write(PIN_LED_B, b);
}
