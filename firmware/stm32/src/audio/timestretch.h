/*
 * timestretch.h -- change playback speed WITHOUT changing pitch (WSOLA).
 *
 * Waveform-Similarity Overlap-Add: the output is built from 20 ms Hann
 * windowed grains with 50 % overlap. For each grain the input read position
 * advances by speed * hop; the exact grain start is searched in +-5 ms for the
 * best waveform match with the natural continuation of the previous grain,
 * so periodic signals (voice, notes) join without phase jumps.
 *
 * Streaming use:
 *     ts_init(&ts, 44100, 2);
 *     ts_set_speed(&ts, 1.25f);                 // any time, even while playing
 *     while (...) {
 *         n = ts_push(&ts, pcm, frames);        // returns frames accepted
 *         m = ts_pull(&ts, out, out_cap);       // returns frames produced
 *     }
 * At speed 1.00 the output equals the input exactly and is not delayed; only
 * the first hop (10 ms) after ts_init/ts_reset is faded in by the window.
 * CPU: about 6 MIPS at 44.1 kHz stereo on Cortex-M4F. RAM: sizeof(ts_t) ~ 26 KB.
 * (The CPU figure is an estimate from the operation count, not yet measured
 * on hardware.)
 */
#ifndef TIMESTRETCH_H
#define TIMESTRETCH_H

#include "platform.h"

#define TS_SPEED_MIN    0.50f
#define TS_SPEED_MAX    2.00f
#define TS_MAX_FS       48000u
#define TS_MAX_CH       2u
#define TS_MAX_N        ((TS_MAX_FS / 50u) & ~1u)        /* 20 ms grain   */
#define TS_MAX_HOP      (TS_MAX_N / 2u)
#define TS_BUF_FRAMES   4096u                            /* power of two  */

typedef struct {
    uint32_t fs, ch;
    uint32_t N, hop, search;        /* grain, output hop, search radius (frames) */
    float    speed;

    int16_t  buf[TS_BUF_FRAMES * TS_MAX_CH];   /* input ring, absolute frame index */
    uint64_t buf_start;             /* absolute index of oldest frame kept           */
    uint64_t buf_end;               /* absolute index one past newest frame          */

    double   ideal_pos;             /* ideal input position of next grain            */
    uint64_t prev_pos;              /* chosen start of previous grain                */
    int      have_prev;

    float    win[TS_MAX_N];
    float    overlap[TS_MAX_HOP * TS_MAX_CH];  /* windowed tail of previous grain */
    int16_t  out[TS_MAX_HOP * TS_MAX_CH];
    uint32_t out_len, out_rd;       /* frames in out[], frames already pulled        */
    int      flushing;
    uint64_t frames_out;            /* statistics                                    */
} ts_t;

void     ts_init(ts_t *ts, uint32_t fs, uint32_t channels);
void     ts_reset(ts_t *ts);                     /* drop everything (after seek) */
void     ts_set_speed(ts_t *ts, float speed);    /* clamped to [0.5, 2.0]        */
float    ts_get_speed(const ts_t *ts);
uint32_t ts_space(const ts_t *ts);               /* frames ts_push will accept   */
uint32_t ts_push(ts_t *ts, const int16_t *in, uint32_t frames);
uint32_t ts_pull(ts_t *ts, int16_t *out, uint32_t max_frames);
void     ts_flush(ts_t *ts);                     /* end of input: pad with zeros */
/* Input position (frames since reset) of the audio being output right now.
 * Use it for the progress bar: it advances at speed x real time. */
uint64_t ts_source_pos(const ts_t *ts);

#endif
