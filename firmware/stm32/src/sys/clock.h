#ifndef CLOCK_H
#define CLOCK_H
#include <stdint.h>

void clock_init(void);                       /* 168 MHz from 8 MHz HSE, FPU on */
/* Program PLLI2S for sample rate fs; returns I2SDIV/ODD for SPIx->I2SPR.
 * Supported: 8000, 16000, 22050, 32000, 44100, 48000. Returns -1 otherwise. */
int  clock_set_audio_rate(uint32_t fs, uint32_t *i2sdiv, uint32_t *odd);
int  clock_audio_rate_supported(uint32_t fs);

#endif
