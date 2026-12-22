/*
 * periph.h -- small peripherals: ADC, rotary encoder, vibration PWM, LEDs.
 * periph.h —— 小型外设：ADC、旋转编码器、振动 PWM、LED。
 */
#ifndef PERIPH_H
#define PERIPH_H

#include <stdint.h>

/* ADC1, single conversion, 12 bit. Returns millivolts at the pin.
 * ADC1，单次转换，12 位。返回引脚上的毫伏值。 */
void     adc_init(void);
uint32_t adc_read_mv(uint32_t channel);

/* Rotary encoder on a timer in encoder mode. Returns detents since last call.
 * 旋转编码器接在工作于编码器模式的定时器上。返回自上次调用以来转过的格数。 */
void     encoder_init(void);
int32_t  encoder_delta(void);

/* Vibration motor PWM, TIM3 CH4, 20 kHz. level 0..100 %
 * 振动马达 PWM，TIM3 CH4，20 kHz。强度 0..100 % */
void     vib_pwm_init(void);
void     vib_pwm_set(uint32_t level_pct);

/* RGB status LED (GPIO high = on)
 * RGB 状态 LED（GPIO 高电平 = 亮） */
void     led_init(void);
void     led_set(int r, int g, int b);

#endif
