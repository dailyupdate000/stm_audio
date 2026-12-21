/*
 * resampler.h -- streaming sample-rate converter (any ratio), int16 interleaved.
 *
 * 4-point cubic Hermite interpolation. When downsampling, a 4th-order
 * Butterworth low-pass (two biquads) at 0.45 * out_fs runs first to limit
 * aliasing. Good enough for speech and for feeding a headset; for
 * hi-fi 44.1 <-> 48 kHz conversion choose a matching I2S rate instead (the
 * audio engine does that automatically when the codec supports the rate).
 *
 *     rs_init(&rs, 48000, 16000, 2);
 *     produced = rs_process(&rs, in, in_frames, out, out_cap, &used);
 */
#ifndef RESAMPLER_H
#define RESAMPLER_H

#include "platform.h"

#define RS_MAX_CH 2u

typedef struct { float b0, b1, b2, a1, a2, z1, z2; } rs_biquad_t;

typedef struct {
    uint32_t in_fs, out_fs, ch;
    double   step;                       /* input frames per output frame */
    double   frac;                       /* position between hist[1] and hist[2] */
    float    hist[RS_MAX_CH][4];         /* x[-1], x[0], x[1], x[2] */
    int      primed;                     /* history frames received (0..3) */
    int      use_lpf;
    rs_biquad_t lpf[RS_MAX_CH][2];
} resampler_t;

void     rs_init(resampler_t *rs, uint32_t in_fs, uint32_t out_fs, uint32_t channels);
void     rs_reset(resampler_t *rs);
int      rs_is_bypass(const resampler_t *rs);
/* Converts up to in_frames input frames. Stops when out_cap is reached.
 * *in_used = input frames consumed. Returns output frames written. */
uint32_t rs_process(resampler_t *rs, const int16_t *in, uint32_t in_frames,
                    int16_t *out, uint32_t out_cap, uint32_t *in_used);
/* Mono helper: mixes interleaved stereo to mono (average). */
void     rs_mix_mono(const int16_t *in, uint32_t frames, uint32_t ch, int16_t *out);

#endif
