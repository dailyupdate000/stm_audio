/* resampler.c -- see resampler.h */
/*
 * Streaming sample-rate converter between the file rate and the engine rate,
 * called from fill_stage() in audio_engine.c (main loop only, no ISR use).
 *
 * Method (docs/algorithms.md section 2):
 *   1. If out_fs < in_fs: 4th-order Butterworth low-pass at 0.45 * out_fs,
 *      built as two cascaded biquads, run at the INPUT rate (anti-aliasing).
 *   2. 4-point cubic Hermite (Catmull-Rom) interpolation at fractional input
 *      positions that advance by step = in_fs / out_fs per output frame.
 *   in_fs == out_fs: plain copy (bit exact), the common wired-music case.
 *
 * State per channel: hist[c][0..3] = the last four (filtered) input frames
 * x[-1], x[0], x[1], x[2]; frac (0 <= frac < 1 when emitting) is the output
 * position between hist[1] and hist[2]. Units: frames throughout.
 *
 * Quality: the 12 kHz -> 4 kHz fold test (48 -> 16 kHz) leaves about -25 dB.
 * Enough for speech features (mel bands stop at 7.6 kHz) and headsets; for
 * music the engine avoids resampling by choosing a matching I2S rate.
 *
 * HINT: if downsampled speech sounds dull, the 0.45 factor (cut-off relative
 *       to out_fs) can move towards 0.48 at the cost of more aliasing; if it
 *       sounds "zingy", lower it. Test with the 12 kHz tone case in tests/host.
 * HINT: when upsampling (e.g. 44.1 -> 48 kHz for Bluetooth) there is no
 *       filter at all; Hermite's own smoothing is the only image rejection.
 */
#include "resampler.h"
#include <math.h>
#include <string.h>

/*
 * RBJ "audio EQ cookbook" low-pass biquad, coefficients normalised by a0.
 * Two of these with Q = 0.5412 and Q = 1.3066 (the pole-pair Qs of a 4th-order
 * Butterworth, 1 / (2 cos(pi/8)) and 1 / (2 cos(3pi/8))) give a maximally
 * flat 4th-order response with -3 dB at fc.
 */
static void biquad_lowpass(rs_biquad_t *q, float fc, float fs, float Q)
{
    float w0 = 2.0f * 3.14159265f * fc / fs;
    float alpha = sinf(w0) / (2.0f * Q), cw = cosf(w0);
    float a0 = 1.0f + alpha;
    q->b0 = (1.0f - cw) * 0.5f / a0;
    q->b1 = (1.0f - cw) / a0;
    q->b2 = q->b0;
    q->a1 = -2.0f * cw / a0;
    q->a2 = (1.0f - alpha) / a0;
    q->z1 = q->z2 = 0.0f;
}

/* One sample through the biquad. Transposed direct form II needs only two
 * state values and behaves well in float. */
static inline float biquad_run(rs_biquad_t *q, float x)      /* transposed DF-II */
{
    float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

/* Set up in_fs -> out_fs (Hz) for 1..RS_MAX_CH channels; clears all state.
 * The first output appears after 3 input frames (history priming). */
void rs_init(resampler_t *rs, uint32_t in_fs, uint32_t out_fs, uint32_t channels)
{
    memset(rs, 0, sizeof *rs);
    rs->in_fs = in_fs;
    rs->out_fs = out_fs;
    rs->ch = channels > RS_MAX_CH ? RS_MAX_CH : (channels ? channels : 1u);
    /* input frames advanced per output frame: > 1 when downsampling */
    rs->step = (double)in_fs / (double)out_fs;
    rs->use_lpf = out_fs < in_fs;
    if (rs->use_lpf) {
        for (uint32_t c = 0; c < rs->ch; c++) {             /* Butterworth Q values */
            biquad_lowpass(&rs->lpf[c][0], 0.45f * (float)out_fs, (float)in_fs, 0.5412f);
            biquad_lowpass(&rs->lpf[c][1], 0.45f * (float)out_fs, (float)in_fs, 1.3066f);
        }
    }
}

void rs_reset(resampler_t *rs)
{
    rs_init(rs, rs->in_fs, rs->out_fs, rs->ch);
}

int rs_is_bypass(const resampler_t *rs) { return rs->in_fs == rs->out_fs; }

/* Catmull-Rom / cubic Hermite between y1 and y2, t in [0,1) */
/*
 * y[0..3] = x[-1], x[0], x[1], x[2]. The slopes at x[0] and x[1] are the
 * central differences (x[1] - x[-1]) / 2 and (x[2] - x[0]) / 2; c0..c3 are
 * the polynomial coefficients, evaluated with Horner's rule. Passes exactly
 * through x[0] at t = 0 and x[1] at t = 1.
 */
static inline float hermite(const float *y, float t)
{
    float c0 = y[1];
    float c1 = 0.5f * (y[2] - y[0]);
    float c2 = y[0] - 2.5f * y[1] + 2.0f * y[2] - 0.5f * y[3];
    float c3 = 0.5f * (y[3] - y[0]) + 1.5f * (y[1] - y[2]);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

/*
 * The loop alternates two steps:
 *   - EMIT while frac < 1: the output point lies between hist[1] and hist[2],
 *     so interpolate, then frac += step.
 *   - SHIFT one input frame into the history (through the low-pass when
 *     downsampling); the interpolation point moves one frame closer, so
 *     frac -= 1.
 * It stops when out_cap is reached (leftover input is reported via *in_used,
 * the caller passes it again next time) or when the input is used up. All
 * state (hist, frac, filters) carries over, so calls may split the stream
 * anywhere without a seam. frac is a double: no drift over long files.
 */
uint32_t rs_process(resampler_t *rs, const int16_t *in, uint32_t in_frames,
                    int16_t *out, uint32_t out_cap, uint32_t *in_used)
{
    uint32_t ch = rs->ch, used = 0, produced = 0;

    if (rs_is_bypass(rs)) {
        uint32_t n = AB_MIN(in_frames, out_cap);
        memcpy(out, in, n * ch * sizeof(int16_t));
        *in_used = n;
        return n;
    }

    for (;;) {
        /* emit while the interpolation point lies between hist[1] and hist[2] */
        while (rs->primed >= 3 && rs->frac < 1.0) {
            if (produced >= out_cap) { *in_used = used; return produced; }
            for (uint32_t c = 0; c < ch; c++) {
                float y = hermite(rs->hist[c], (float)rs->frac);
                out[produced * ch + c] = ab_sat16((int32_t)lrintf(y));
            }
            produced++;
            rs->frac += rs->step;
        }
        if (used >= in_frames) break;
        /* shift one input frame into the history */
        for (uint32_t c = 0; c < ch; c++) {
            float x = (float)in[used * ch + c];
            if (rs->use_lpf) x = biquad_run(&rs->lpf[c][1], biquad_run(&rs->lpf[c][0], x));
            rs->hist[c][0] = rs->hist[c][1];
            rs->hist[c][1] = rs->hist[c][2];
            rs->hist[c][2] = rs->hist[c][3];
            rs->hist[c][3] = x;
        }
        used++;
        /* priming: after 3 frames hist[1..3] hold x0..x2 (hist[0] is still 0),
         * and the first output is x0 itself at frac = 0 */
        if (rs->primed < 3) rs->primed++;
        else rs->frac -= 1.0;
    }
    *in_used = used;
    return produced;
}

/* Average of L and R (not the sum), so the result always fits in int16.
 * Mono input is copied as is; in == out is allowed in that case. */
void rs_mix_mono(const int16_t *in, uint32_t frames, uint32_t ch, int16_t *out)
{
    if (ch == 1u) { if (out != in) memmove(out, in, frames * sizeof(int16_t)); return; }
    for (uint32_t i = 0; i < frames; i++)
        out[i] = (int16_t)(((int32_t)in[2u * i] + in[2u * i + 1u]) / 2);
}
