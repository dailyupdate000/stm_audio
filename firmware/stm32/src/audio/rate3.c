/* rate3.c -- see rate3.h. Polyphase FIR interpolator and decimator, factor 3. */
/*
 * Runs INSIDE the I2S DMA interrupts (audio_engine.c: i2s_tx_fill uses up3,
 * i2s_rx_data uses down3), only on the Bluetooth route when the engine runs
 * at 16 kHz and the module's I2S at 48 kHz. So: fixed-point only, no
 * allocation, bounded time per call (one DMA half-buffer: 240 frames at
 * 48 kHz = 80 frames at 16 kHz). Design, response and test numbers:
 * docs/algorithms.md section 2.1.
 *
 * Fixed point: coefficients are Q15 (32768 = 1.0) with an overall gain of 3.
 * Why gain 3: interpolating by 3 is "insert two zeros after every sample, then
 * low-pass"; the zeros lower the level by 3, so the filter puts it back. Each
 * polyphase branch (h[p], h[p+3], h[p+6], ...) sums to exactly 32768, so a DC
 * input comes out unchanged in every output phase (no 16 kHz ripple).
 * The decimator uses the same filter and divides by 3 * 32768.
 *
 * History rings are "doubled": each new sample is written at pos AND at
 * pos + length, so the newest-first window x[0..len) starting at pos is
 * always contiguous in memory and the inner loop needs no wrap check.
 *
 * HINT: if the Bluetooth headset sounds muffled in practice mode, that is
 *       mostly the HFP link (CVSD: 4 kHz, mSBC: 8 kHz), not this filter, which
 *       is flat to 3.4 kHz and -1.3 dB at 6 kHz.
 * HINT: to redesign the filter, rerun the numpy lines below, keep 48 taps
 *       (RATE3_TAPS must stay a multiple of 3) and re-fix each phase sum to
 *       32768; then run test_rate3 on the PC.
 */
#include "rate3.h"
#include "platform.h"
#include <string.h>

/* numpy: n = arange(48) - 23.5; h = 2*fc/fs * sinc(2*fc/fs*n) * kaiser(48, 8);
 * fc = 7000, fs = 48000; h /= sum(h); q = round(h * 3 * 32768), then each of
 * the three phases (q[p::3]) corrected to sum to exactly 32768. */
/* Symmetric (linear phase): group delay 23.5 samples at 48 kHz = 0.49 ms. */
const int16_t rate3_coef[RATE3_TAPS] = {
        1,     9,    15,    -2,   -53,   -96,   -50,   126,   321,   293,  -118,  -719,
     -942,  -265,  1149,  2216,  1569, -1156, -4378, -5035,  -538,  9019, 20151, 27635,
    27635, 20151,  9019,  -538, -5035, -4378, -1156,  1569,  2216,  1149,  -265,  -942,
     -719,  -118,   293,   321,   126,   -50,   -96,   -53,    -2,    15,     9,     1,
};

/* Zero history = silence before the first sample. Call with IRQs off if the
 * interrupt could be using the state (audio_engine.c reconfigure() does). */
void up3_init(up3_t *u) { memset(u, 0, sizeof *u); }

/* y[3m + p] = sum_k h[3k + p] * x[m - k],  k = 0..15 */
/*
 * in: n stereo frames at 16 kHz; out: 3n stereo frames at 48 kHz.
 * Polyphase: instead of filtering the zero-stuffed 48 kHz signal (2/3 of the
 * products would be "times zero"), each output phase p uses only its 16 taps
 * h[p], h[p+3], ... against the last 16 real input samples.
 * Cost: 16 MACs per output sample and channel.
 */
void up3_run(up3_t *u, const int16_t *in, uint32_t n, int16_t *out)
{
    for (uint32_t m = 0; m < n; m++) {
        /* step pos backwards, so x[0] = newest, x[k] = k samples older */
        u->pos = (u->pos == 0u ? RATE3_PHASE : u->pos) - 1u;      /* newest sample first */
        for (uint32_t c = 0; c < 2u; c++) {
            u->hist[c][u->pos] = u->hist[c][u->pos + RATE3_PHASE] = in[2u * m + c];
        }
        for (uint32_t p = 0; p < 3u; p++) {
            for (uint32_t c = 0; c < 2u; c++) {
                const int16_t *x = &u->hist[c][u->pos];
                /* Headroom: |x| <= 32768 and the sum of |h| over one phase is
                 * about 55k, so int32 cannot overflow. */
                int32_t acc = 0;                    /* |acc| <= 32768 * 55k < 2^31 */
                for (uint32_t k = 0; k < RATE3_PHASE; k++) acc += (int32_t)rate3_coef[3u * k + p] * x[k];
                /* Q15 -> int16 with round-to-nearest (+0.5 LSB, then >> 15) */
                out[2u * (3u * m + p) + c] = ab_sat16((acc + 16384) >> 15);
            }
        }
    }
}

void down3_init(down3_t *d) { memset(d, 0, sizeof *d); }

/* y[m] = (1/3) sum_j h[j] * x[3m - j],  j = 0..47 */
/*
 * in: n stereo frames at 48 kHz, only the LEFT slot is used (the module puts
 * the headset mic there); out: mono 16 kHz. Every input goes into the
 * history, but the 48-tap filter is evaluated only on every 3rd input (the
 * outputs that are kept), so the cost is 16 MACs per input sample. d->phase
 * carries across calls, so n need not be a multiple of 3.
 */
uint32_t down3_run(down3_t *d, const int16_t *in, uint32_t n, int16_t *out)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        d->pos = (d->pos == 0u ? RATE3_TAPS : d->pos) - 1u;
        d->hist[d->pos] = d->hist[d->pos + RATE3_TAPS] = in[2u * i];   /* left slot */
        if (++d->phase < 3u) continue;
        d->phase = 0;
        const int16_t *x = &d->hist[d->pos];
        /* int64: all 48 taps together sum |h| to about 3 x 55k, which with
         * full-scale input can exceed 2^31. */
        int64_t acc = 0;
        for (uint32_t j = 0; j < RATE3_TAPS; j++) acc += (int32_t)rate3_coef[j] * x[j];
        /* undo the gain of 3 and the Q15 scale; C division truncates toward
         * zero (no rounding), an error below 1 LSB */
        out[o++] = ab_sat16((int32_t)(acc / 98304));                /* 3 * 32768 */
    }
    return o;
}
