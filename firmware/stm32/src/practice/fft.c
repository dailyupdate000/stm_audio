/* fft.c -- iterative Cooley-Tukey radix-2 DIT FFT. */
/*
 * Used by features.c: one 512-point FFT per 20 ms feature frame (the 400
 * windowed samples, zero-padded to 512) to get the power spectrum for the
 * mel bands. The input is real, but this is a plain complex FFT: the caller
 * puts the samples in re[] and zeros in im[]. Simple, and fast enough here
 * (512-point, ~2300 butterflies per frame).
 *
 * Memory: fft_t holds n/2 cosine and n/2 sine values (2 x 256 floats = 2 KB
 * for FFT_MAX_N = 512). The data arrays belong to the caller.
 *
 * Convention: forward transform, X[k] = sum_t x[t] * exp(-2*pi*i*k*t/n), no
 * scaling. Output in natural order (bins 0..n-1; for real input bins
 * n/2+1..n-1 are the mirror images of 1..n/2-1).
 */
#include "fft.h"
#include <math.h>

/* Prepare twiddle tables for size n (power of two, 2..FFT_MAX_N).
 * Stores W^k = exp(-2*pi*i*k/n) = cos(a) + i*sin(a), a = -2*pi*k/n, for
 * k = 0 .. n/2-1 (a butterfly never needs more). Returns -1 for a bad n. */
int fft_init(fft_t *f, uint32_t n)
{
    /* (n & (n - 1)) is non-zero unless n is a power of two */
    if (n < 2u || n > FFT_MAX_N || (n & (n - 1u))) return -1;
    f->n = n;
    f->log2n = 0;
    while ((1u << f->log2n) < n) f->log2n++;
    for (uint32_t k = 0; k < n / 2u; k++) {
        float a = -2.0f * 3.14159265358979f * (float)k / (float)n;
        f->cos_t[k] = cosf(a);
        f->sin_t[k] = sinf(a);
    }
    return 0;
}

/* Reverse the lowest `bits` bits of x (e.g. bits = 3: 001 -> 100). */
static uint32_t bit_reverse(uint32_t x, uint32_t bits)
{
    uint32_t r = 0;
    for (uint32_t i = 0; i < bits; i++) { r = (r << 1) | (x & 1u); x >>= 1; }
    return r;
}

/* In-place forward FFT of re[0..n-1] + i*im[0..n-1]. */
void fft_run(const fft_t *f, float *re, float *im)
{
    uint32_t n = f->n;
    /* Step 1: decimation-in-time needs the input in bit-reversed order.
     * Swap each pair once (only when j > i, otherwise it would swap back). */
    for (uint32_t i = 0; i < n; i++) {
        uint32_t j = bit_reverse(i, f->log2n);
        if (j > i) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    /* Step 2: log2(n) stages. Stage `size` merges pairs of DFTs of length
     * size/2 into DFTs of length `size`. The twiddle for this stage is
     * exp(-2*pi*i*k/size) = table entry k * (n / size) (tstep). */
    for (uint32_t size = 2; size <= n; size <<= 1) {
        uint32_t half = size >> 1, tstep = n / size;
        for (uint32_t start = 0; start < n; start += size) {
            for (uint32_t k = 0; k < half; k++) {
                float wr = f->cos_t[k * tstep], wi = f->sin_t[k * tstep];
                uint32_t a = start + k, b = a + half;
                /* Butterfly: x = W * X[b] (complex multiply), then
                 *   X[a]' = X[a] + x,   X[b]' = X[a] - x. */
                float xr = re[b] * wr - im[b] * wi;
                float xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr; im[b] = im[a] - xi;
                re[a] += xr;        im[a] += xi;
            }
        }
    }
    /* HINT: to check the FFT, feed a cosine of exactly k0 cycles per n
     * samples: re[k0] and re[n-k0] should both be n/2, all else ~0. */
}
