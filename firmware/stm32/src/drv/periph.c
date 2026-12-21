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
 */
#include "periph.h"
#include "board.h"
#include "gpio.h"

#ifndef ENC_COUNTS_PER_DETENT
#define ENC_COUNTS_PER_DETENT 4      /* EC11: 4 edges per click; some encoders need 2 */
#endif

/* ---------------- ADC1 (RM0090 section 13) ------------------------------ */
/* One-time setup. Sampling time is set to the maximum on every channel so the
 * high-impedance 100k/100k battery divider can charge the sample capacitor. */
void adc_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    gpio_analog(PIN_VBAT_SENSE);
    gpio_analog(PIN_HS_BTN_SENSE);
    ADC->CCR = ADC_CCR_ADCPRE_0;                        /* PCLK2 / 4 = 21 MHz */
    ADC1->CR1 = 0;                                       /* 12-bit */
    ADC1->CR2 = ADC_CR2_ADON;                            /* on; single conv., right aligned */
    /* SMPx fields are 3 bits per channel; 111 = 480 cycles. */
    ADC1->SMPR1 = 0x07FFFFFFu;                           /* 480 cycles on ch 10..18: high-impedance dividers */
    ADC1->SMPR2 = 0x3FFFFFFFu;                           /* 480 cycles on ch 0..9 */
}

/* Convert channel `ch` once and return millivolts at the PIN (not the battery:
 * the caller multiplies by VBAT_DIVIDER). Blocking: (480 + 12) cycles at 21 MHz
 * = ~23 us. Assumes VREF+ = 3.3 V. If EOC never comes (ADC not initialised)
 * the guard loop gives up and a stale value is returned. */
uint32_t adc_read_mv(uint32_t ch)
{
    ADC1->SQR3 = ch;                                     /* SQ1 = ch; SQR1.L = 0 -> 1 conversion */
    ADC1->CR2 |= ADC_CR2_SWSTART;
    for (uint32_t guard = 0; !(ADC1->SR & ADC_SR_EOC) && guard < 100000u; guard++) { }
    return (ADC1->DR & 0xFFFu) * 3300u / 4095u;          /* reading DR also clears EOC */
}

/* ---------------- Encoder (RM0090 18.3.16) ------------------------------ */
static uint16_t s_enc_last;                              /* CNT at the previous encoder_delta() */
static int32_t  s_enc_rem;                               /* counts not yet worth a full detent */

/* The timer counts the quadrature edges by itself, so no step is ever lost
 * even if the main loop is slow; encoder_delta() just reads the difference. */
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
    ENC_TIM->SMCR = 3u << TIM_SMCR_SMS_Pos;              /* encoder mode 3: count both edges of both inputs */
    /* CC1S = CC2S = 01: IC1 <- TI1, IC2 <- TI2 (inputs). ICxF = 1111: fDTS/32, N = 8.
     * That is only ~3 us (TIM4, 84 MHz) or ~1.5 us (TIM1, 168 MHz): it removes
     * glitches, not contact bounce. Bounce cancels out in the signed count (+1/-1)
     * and the 4-counts-per-detent division in encoder_delta(). */
    ENC_TIM->CCMR1 = (1u << TIM_CCMR1_CC1S_Pos) | (1u << TIM_CCMR1_CC2S_Pos) |
                     (0xFu << TIM_CCMR1_IC1F_Pos) | (0xFu << TIM_CCMR1_IC2F_Pos);   /* max filter */
    ENC_TIM->CCER = 0;                                   /* swap A/B to reverse direction */
    ENC_TIM->ARR = 0xFFFF;                               /* full 16-bit range, wraps */
    ENC_TIM->CNT = 0;
    ENC_TIM->CR1 = TIM_CR1_CEN;
    s_enc_last = 0;
}

/* Whole detents turned since the last call (+ = clockwise with A/B as wired).
 * The int16_t cast makes CNT wrap-around (0xFFFF -> 0) come out right as long
 * as fewer than 32768 counts pass between calls. */
int32_t encoder_delta(void)
{
    uint16_t now = (uint16_t)ENC_TIM->CNT;
    s_enc_rem += (int16_t)(now - s_enc_last);
    s_enc_last = now;
    int32_t det = s_enc_rem / ENC_COUNTS_PER_DETENT;
    s_enc_rem -= det * ENC_COUNTS_PER_DETENT;            /* keep the remainder (with sign) */
    return det;
}

/* ---------------- Vibration PWM: TIM3 CH4 ------------------------------- */
#define VIB_ARR ((TIM_APB1_HZ / 20000u) - 1u)            /* 20 kHz: inaudible */
                                                         /* 84 MHz / 20 kHz = 4200 -> ARR 4199 */

/* PB1 drives the gate of Q1 (AO3400 MOSFET), which switches the coin motor. */
void vib_pwm_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    gpio_af(PIN_VIB_PWM, 2, 0);
    TIM3->PSC = 0;                                       /* timer clock 84 MHz, no prescale */
    TIM3->ARR = VIB_ARR;
    TIM3->CCMR2 = (6u << TIM_CCMR2_OC4M_Pos) | TIM_CCMR2_OC4PE;   /* PWM mode 1 */
    TIM3->CCER = TIM_CCER_CC4E;                          /* output enabled, active high */
    TIM3->CCR4 = 0;                                      /* motor off */
    TIM3->EGR = TIM_EGR_UG;                              /* load PSC/ARR/CCR preload now */
    TIM3->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
}

/* Duty cycle 0..100 %. CCR4 = ARR + 1 at 100 % keeps the output always high
 * (PWM mode 1 output is high while CNT < CCR4). Takes effect at the next period. */
void vib_pwm_set(uint32_t pct)
{
    if (pct > 100u) pct = 100u;
    TIM3->CCR4 = (VIB_ARR + 1u) * pct / 100u;
}

/* ---------------- LED ---------------------------------------------------- */
void led_init(void)
{
    gpio_out(PIN_LED_R, 0);                              /* 0 = GPIO_PP, push-pull */
    gpio_out(PIN_LED_G, 0);
    gpio_out(PIN_LED_B, 0);
    led_set(0, 0, 0);
}

/* Each argument 0/1 = pin level (no PWM dimming). */
void led_set(int r, int g, int b)
{
    gpio_write(PIN_LED_R, r);
    gpio_write(PIN_LED_G, g);
    gpio_write(PIN_LED_B, b);
}
