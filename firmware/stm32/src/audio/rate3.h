/*
 * rate3.h -- convert 16 kHz <-> 48 kHz (factor 3) for the Bluetooth module.
 *
 * Why: the Bluetooth module (FSC-BT1036C) is set to ONE fixed I2S format,
 * 48 kHz (AT+I2SCFG=3, AT+HFPSR=48000), for both music and voice. Changing
 * it means a module restart, which would drop the headset. The practice
 * pipeline, however, works at 16 kHz (speech features, pitch, recording).
 * So when the engine runs at 16 kHz and the route is Bluetooth, the audio
 * engine converts at the I2S boundary, inside the DMA interrupt:
 *
 *   engine 16 kHz --up3--> I2S3 48 kHz --> module --> headset (HFP)
 *   engine 16 kHz <-down3-- I2S3 48 kHz <-- module <-- headset microphone
 *
 * Filter: 48-tap linear-phase low-pass (Kaiser window, beta 8, cut-off
 * 7 kHz at 48 kHz). Pass band flat to 0.0002 dB up to 3.4 kHz and -1.3 dB at
 * 6 kHz; images and aliases above 10 kHz are at least 81 dB down. (Bluetooth
 * voice is 8 kHz wide at best: wide-band speech, mSBC.) Delay: 0.5 ms.
 * Design script and maths: docs/algorithms.md section 2.1.
 *
 * Cost on the STM32F429/F407 (same core, same 168 MHz): about 1.5 M multiply-adds per second for up3 (stereo)
 * and 0.8 M for down3. At 3-4 cycles per tap (loads + multiply-add) that is
 * roughly 3-6 % of the CPU at 168 MHz: an estimate, to be measured.
 */
#ifndef RATE3_H
#define RATE3_H

#include <stdint.h>

#define RATE3_TAPS   48u
#define RATE3_PHASE  (RATE3_TAPS / 3u)      /* 16 taps per output phase */

typedef struct {
    int16_t  hist[2][2u * RATE3_PHASE];     /* per channel, doubled ring: contiguous reads */
    uint32_t pos;
} up3_t;

typedef struct {
    int16_t  hist[2u * RATE3_TAPS];
    uint32_t pos, phase;
} down3_t;

void     up3_init(up3_t *u);
/* in: n stereo frames at 16 kHz; out: 3*n stereo frames at 48 kHz. */
void     up3_run(up3_t *u, const int16_t *in, uint32_t n, int16_t *out);

void     down3_init(down3_t *d);
/* in: n stereo frames at 48 kHz, the LEFT slot is used (the module sends the
 * microphone there); out: mono 16 kHz samples. Returns how many were written
 * (n/3, give or take one, depending on the running phase). */
uint32_t down3_run(down3_t *d, const int16_t *in, uint32_t n, int16_t *out);

extern const int16_t rate3_coef[RATE3_TAPS];   /* Q15, gain 3 (each phase sums to 32768) */

#endif
