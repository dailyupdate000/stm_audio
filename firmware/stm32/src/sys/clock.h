#ifndef CLOCK_H
#define CLOCK_H
#include <stdint.h>

void clock_init(void);                       /* 168 MHz from 8 MHz HSE, FPU on / 由 8 MHz HSE 得到 168 MHz，开启 FPU */
/* Program PLLI2S for sample rate fs; returns I2SDIV/ODD for SPIx->I2SPR.
 * Supported: 8000, 16000, 22050, 32000, 44100, 48000. Returns -1 otherwise.
 * 按采样率 fs 配置 PLLI2S；返回用于 SPIx->I2SPR 的 I2SDIV/ODD。
 * 支持：8000、16000、22050、32000、44100、48000。其他值返回 -1。 */
int  clock_set_audio_rate(uint32_t fs, uint32_t *i2sdiv, uint32_t *odd);
int  clock_audio_rate_supported(uint32_t fs);

#endif
