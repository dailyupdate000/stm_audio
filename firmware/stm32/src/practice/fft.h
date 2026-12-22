/* fft.h -- in-place radix-2 complex FFT (float). Size fixed at init (power of 2, <= 512).
 * fft.h -- 原地基 2 复数 FFT（浮点）。长度在初始化时固定（2 的幂，<= 512）。 */
#ifndef FFT_H
#define FFT_H

#include "platform.h"

#define FFT_MAX_N 512u

typedef struct {
    uint32_t n, log2n;
    float cos_t[FFT_MAX_N / 2u];
    float sin_t[FFT_MAX_N / 2u];
} fft_t;

int  fft_init(fft_t *f, uint32_t n);            /* -1 if n is not a power of two / n 不是 2 的幂则返回 -1 */
void fft_run(const fft_t *f, float *re, float *im);

#endif
