/*
 * timestretch.c -- WSOLA time-scale modification. See timestretch.h.
 *
 * Grain k is the windowed input segment x[c_k .. c_k + N). Output hop k is
 *     y[n] = x[c_{k-1} + hop + n] * w[hop + n]  +  x[c_k + n] * w[n],  n < hop
 * The periodic Hann window satisfies w[n] + w[n + hop] = 1, so when
 * c_k = c_{k-1} + hop (speed 1) the output equals the input exactly.
 * c_k is searched in [p_k - S, p_k + S] around the ideal position
 * p_k = p_{k-1} + speed * hop, maximising the normalised cross-correlation of
 * x[c_k ...] with the natural continuation x[c_{k-1} + hop ...].
 */
/*
 * Where it sits: audio_engine.c pushes resampled stereo frames at the engine
 * rate (ts_push) and pulls stretched frames (ts_pull), both from the main
 * loop. Nothing here is touched by an interrupt. Background and test results:
 * docs/algorithms.md section 1.
 *
 * Sizes at 48 kHz (they scale with fs; all in frames):
 *     N = 960 (20 ms grain), hop = 480 (10 ms), search S = 240 (+-5 ms).
 * At 16 kHz: N = 320, hop = 160, S = 80.
 *
 * Input ring: ts->buf holds TS_BUF_FRAMES (4096) frames addressed by an
 * ABSOLUTE frame index (uint64, counted since ts_reset). The ring slot is
 * index & (TS_BUF_FRAMES - 1). Valid data is [buf_start, buf_end). A grain
 * needs frames up to ideal + S + N, and make_grain() frees everything below
 * min(next_ideal - S, c + hop), so the span a grain needs is at most about
 * N + 2 * S + (speed - 1) * hop: ~1900 frames at speed 2.0 and 48 kHz, well
 * under 4096. The rest of the ring is read-ahead that ts_push may fill.
 *
 * Output: each make_grain() call produces exactly one hop of output into
 * ts->out, which ts_pull() hands out in pieces of any size.
 *
 * The overlap-add per output hop, in words:
 *     out = (falling half of the PREVIOUS grain, kept in ts->overlap)
 *         + (rising half of the CURRENT grain, x[c + n] * w[n]).
 * Then the falling half of the current grain (x[c + hop + n] * w[hop + n]) is
 * stored as the next overlap.
 *
 * HINT: tuning. The grain (fs / 50 = 20 ms) and search (N / 4 = 5 ms) are set
 *       in ts_init(). Longer grains suit music and low voices but echo more
 *       on speech; a wider search finds better joins for low-pitched voices
 *       but costs CPU linearly and needs a bigger TS_BUF_FRAMES. Check any
 *       change with the PC tests (length, 440 Hz pitch, bit-exact at 1.0).
 * HINT: "phasey" or doubled transients at high speed are a known WSOLA
 *       limit, not a bug (docs/algorithms.md section 1, "Limits").
 */
#include "timestretch.h"
#include <math.h>
#include <string.h>

#define TS_PI 3.14159265358979f

/* Pointer to the first channel of the frame with absolute index abs_idx.
 * The mask works because TS_BUF_FRAMES is a power of two. No range check. */
static inline const int16_t *frame_ptr(const ts_t *ts, uint64_t abs_idx)
{
    return &ts->buf[(uint32_t)(abs_idx & (TS_BUF_FRAMES - 1u)) * ts->ch];
}

/* Mono sample (sum of channels) at absolute frame index; zero outside data. */
/* The sum (not the average) is fine: it only feeds the correlation search,
 * whose result does not depend on scale, and int32 cannot overflow. */
static inline int32_t mono_at(const ts_t *ts, uint64_t abs_idx)
{
    if (abs_idx < ts->buf_start || abs_idx >= ts->buf_end) return 0;
    const int16_t *p = frame_ptr(ts, abs_idx);
    return ts->ch == 2u ? (int32_t)p[0] + p[1] : p[0];
}

/* One channel of one frame; zero outside [buf_start, buf_end). The zeros are
 * what pads the tail when flushing at end of file. */
static inline int16_t sample_at(const ts_t *ts, uint64_t abs_idx, uint32_t c)
{
    if (abs_idx < ts->buf_start || abs_idx >= ts->buf_end) return 0;
    return frame_ptr(ts, abs_idx)[c];
}

/*
 * Set up for sample rate fs (clamped to TS_MAX_FS) and 1..TS_MAX_CH
 * channels. Clears everything, including the input ring (which may have been
 * lent out as scratch by the audio engine). Speed starts at 1.0.
 */
void ts_init(ts_t *ts, uint32_t fs, uint32_t channels)
{
    memset(ts, 0, sizeof *ts);
    if (fs > TS_MAX_FS) fs = TS_MAX_FS;
    if (channels < 1u) channels = 1u;
    if (channels > TS_MAX_CH) channels = TS_MAX_CH;
    ts->fs = fs;
    ts->ch = channels;
    /* N = 20 ms, forced even so hop = N / 2 is exact */
    ts->N = (fs / 50u) & ~1u;
    if (ts->N > TS_MAX_N) ts->N = TS_MAX_N;
    if (ts->N < 16u) ts->N = 16u;
    ts->hop = ts->N / 2u;
    ts->search = ts->N / 4u;                       /* +-5 ms */
    /* PERIODIC Hann (divide by N, not N - 1): only this form makes
     * w[n] + w[n + N/2] = 1 exactly, which gives constant gain and the
     * bit-exact pass-through at speed 1. */
    for (uint32_t n = 0; n < ts->N; n++)           /* periodic Hann */
        ts->win[n] = 0.5f - 0.5f * cosf(2.0f * TS_PI * (float)n / (float)ts->N);
    ts->speed = 1.0f;
    ts_reset(ts);
}

/* Forget all audio (after a seek). Keeps fs, channels, window and speed. */
void ts_reset(ts_t *ts)
{
    ts->buf_start = ts->buf_end = 0;
    ts->ideal_pos = 0.0;
    ts->prev_pos = 0;
    ts->have_prev = 0;
    ts->out_len = ts->out_rd = 0;
    ts->flushing = 0;
    ts->frames_out = 0;
    memset(ts->overlap, 0, sizeof ts->overlap);
}

/* Takes effect at the next grain (every hop = 10 ms), so knob changes are
 * smooth: ideal_pos simply advances by a different amount from then on. */
void ts_set_speed(ts_t *ts, float speed)
{
    ts->speed = AB_CLAMP(speed, TS_SPEED_MIN, TS_SPEED_MAX);
}

float ts_get_speed(const ts_t *ts) { return ts->speed; }

/* Free frames in the input ring. */
uint32_t ts_space(const ts_t *ts)
{
    return TS_BUF_FRAMES - (uint32_t)(ts->buf_end - ts->buf_start);
}

/* Copy up to `frames` interleaved frames into the ring; returns how many were
 * accepted (fewer when the ring is full: push the rest after a ts_pull). */
uint32_t ts_push(ts_t *ts, const int16_t *in, uint32_t frames)
{
    uint32_t space = ts_space(ts);
    if (frames > space) frames = space;
    for (uint32_t i = 0; i < frames; i++) {
        int16_t *dst = &ts->buf[(uint32_t)((ts->buf_end + i) & (TS_BUF_FRAMES - 1u)) * ts->ch];
        for (uint32_t c = 0; c < ts->ch; c++) dst[c] = in[i * ts->ch + c];
    }
    ts->buf_end += frames;
    return frames;
}

/* End of input: from now on grains are made even when the ring does not
 * reach `need` yet; missing frames read as zero (see sample_at). */
void ts_flush(ts_t *ts) { ts->flushing = 1; }

/* Start (absolute input frame) of the grain whose rising half was output
 * last. The audio engine converts it to ms for the position display. */
uint64_t ts_source_pos(const ts_t *ts) { return ts->prev_pos; }

/* Normalised correlation of candidate start c against reference start r,
 * over len frames with the given sample step. Returns corr / sqrt(energy). */
/*
 * Only the candidate's energy is in the denominator: the reference r is the
 * same for every candidate, so dividing by its energy too would not change
 * which candidate wins. yy starts at 1e-3 to avoid 0/0 on silence. A step of
 * 2 or 4 uses every 2nd / 4th frame: fine for speech, whose pitch periods
 * are much longer than 4 frames, and 2-4x cheaper.
 */
static float ncc(const ts_t *ts, uint64_t c, uint64_t r, uint32_t len, uint32_t step)
{
    float xy = 0.0f, yy = 1e-3f;
    for (uint32_t n = 0; n < len; n += step) {
        float a = (float)mono_at(ts, r + n);
        float b = (float)mono_at(ts, c + n);
        xy += a * b;
        yy += b * b;
    }
    return xy / sqrtf(yy);
}

/*
 * Choose the start c_k of the next grain near `ideal`.
 *   natural = prev_pos + hop: where the previous grain's waveform continues.
 *   Candidates: [ideal - S, ideal + S], clipped to data still in the ring.
 * Two-stage search to save CPU:
 *   coarse: every 2nd candidate, correlation on every 4th frame;
 *   refine: every candidate within +-2 of the coarse best, every 2nd frame.
 * The correlation length is one hop (10 ms): the part that will overlap.
 * Cost at 48 kHz: about 240 coarse candidates x 120 MACs + 5 x 240 MACs per
 * grain, i.e. roughly 3 M multiply-adds per second.
 */
static uint64_t choose_grain(const ts_t *ts, uint64_t ideal)
{
    if (!ts->have_prev) return ideal;

    uint64_t natural = ts->prev_pos + ts->hop;
    uint64_t lo = ideal > ts->search ? ideal - ts->search : 0u;
    if (lo < ts->buf_start) lo = ts->buf_start;
    uint64_t hi = ideal + ts->search;
    if (hi < lo) hi = lo;

    /* exact continuation available and in range -> perfect splice, skip search */
    /* (exact float compare on purpose: only a true 1.00 takes this path,
     * which is what makes 1.00x bit-exact and nearly free in CPU) */
    if (natural >= lo && natural <= hi && ts->speed == 1.0f) return natural;

    uint32_t len = ts->hop;
    uint64_t best = ideal < lo ? lo : ideal;
    float best_v = -1e30f;

    for (uint64_t c = lo; c <= hi; c += 2u) {               /* coarse */
        float v = ncc(ts, c, natural, len, 4u);
        if (v > best_v) { best_v = v; best = c; }
    }
    uint64_t c0 = best > lo + 2u ? best - 2u : lo;
    uint64_t c1 = best + 2u < hi ? best + 2u : hi;
    best_v = -1e30f;
    for (uint64_t c = c0; c <= c1; c++) {                   /* refine */
        float v = ncc(ts, c, natural, len, 2u);
        if (v > best_v) { best_v = v; best = c; }
    }
    return best;
}

/* Produce one output hop into ts->out. Returns 0 if more input is needed. */
/*
 * Steps: check that every frame the search and the grain might read is in
 * the ring; pick c (choose_grain); overlap-add one hop; advance ideal_pos by
 * speed * hop; free input that no later grain can need.
 */
static int make_grain(ts_t *ts)
{
    uint64_t ideal = (uint64_t)(ts->ideal_pos + 0.5);
    uint64_t need = ideal + ts->search + ts->N;              /* farthest frame read */

    if (ts->buf_end < need && !ts->flushing) return 0;
    /* At end of input: stop once the natural continuation lies entirely past
     * the data (only zeros would follow). The last falling half still held in
     * ts->overlap (<= 10 ms) is not emitted. */
    if (ts->flushing && ts->have_prev && ts->prev_pos + ts->hop >= ts->buf_end) return 0;

    uint64_t c = choose_grain(ts, ideal);
    uint32_t hop = ts->hop, ch = ts->ch;

    /* Overlap-add in float, then round to nearest (lrintf) and saturate.
     * Rounding matters: at speed 1 the two window halves sum to 1 within
     * float error, so rounding restores the exact int16 input. */
    for (uint32_t n = 0; n < hop; n++) {
        float w0 = ts->win[n], w1 = ts->win[hop + n];
        for (uint32_t k = 0; k < ch; k++) {
            float y = ts->overlap[n * ch + k] + w0 * (float)sample_at(ts, c + n, k);
            ts->out[n * ch + k] = ab_sat16((int32_t)lrintf(y));
            ts->overlap[n * ch + k] = w1 * (float)sample_at(ts, c + hop + n, k);
        }
    }
    ts->out_len = hop;
    ts->out_rd = 0;
    ts->frames_out += hop;

    ts->prev_pos = c;
    ts->have_prev = 1;
    /* double, so the fractional part of speed * hop never drifts over a long
     * file (float would lose sub-frame precision after a few minutes) */
    ts->ideal_pos += (double)ts->speed * (double)hop;

    /* free input that no future grain can touch */
    /* The next search starts at next_ideal - S, and the next correlation
     * reference starts at natural = c + hop; keep from the lower of the two. */
    uint64_t next_ideal = (uint64_t)(ts->ideal_pos + 0.5);
    uint64_t keep = next_ideal > ts->search ? next_ideal - ts->search : 0u;
    if (c + hop < keep) keep = c + hop;
    if (keep > ts->buf_end) keep = ts->buf_end;
    if (keep > ts->buf_start) ts->buf_start = keep;
    return 1;
}

/*
 * Copy up to max_frames stretched frames to out (interleaved, ts->ch
 * channels), making new grains as needed. Returns the number written; less
 * than max_frames means "push more input" (or, after ts_flush, the end).
 */
uint32_t ts_pull(ts_t *ts, int16_t *out, uint32_t max_frames)
{
    uint32_t done = 0;
    while (done < max_frames) {
        if (ts->out_rd >= ts->out_len) {
            if (!make_grain(ts)) break;
        }
        uint32_t n = AB_MIN(ts->out_len - ts->out_rd, max_frames - done);
        memcpy(&out[done * ts->ch], &ts->out[ts->out_rd * ts->ch], n * ts->ch * sizeof(int16_t));
        ts->out_rd += n;
        done += n;
    }
    return done;
}
