/*
 * periph.h -- small peripherals: ADC, rotary encoder, vibration PWM, LEDs.
 */
#ifndef PERIPH_H
#define PERIPH_H

#include <stdint.h>

/* ADC1, single conversion, 12 bit. Returns millivolts at the pin. */
void     adc_init(void);
uint32_t adc_read_mv(uint32_t channel);

/* Rotary encoder on a timer in encoder mode. Returns detents since last call. */
void     encoder_init(void);
int32_t  encoder_delta(void);

/* Vibration motor PWM, TIM3 CH4, 20 kHz. level 0..100 % */
void     vib_pwm_init(void);
void     vib_pwm_set(uint32_t level_pct);

/* RGB status LED (GPIO high = on) */
void     led_init(void);
void     led_set(int r, int g, int b);

#endif
