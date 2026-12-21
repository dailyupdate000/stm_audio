/*
 * intonation.c -- melody comparison. The "why" and the overall method are in
 * intonation.h; this file explains each step where it happens.
 *
 * Place in the pipeline: called at the end of compare_run() (compare.c),
 * after the word comparison, with the DTW path already turned into
 * uidx[i] = "user frame spoken at the same moment as reference frame r0+i".
 * Input is the pitch byte of every feature frame (features.c, YIN, quarter
 * semitones above 50 Hz, 0 = unvoiced). Nothing is recomputed from audio.
 *
 * Memory: no static state; ~0.5 KB of stack (the median histogram).
 * Cost: a few passes over at most 600 frames, negligible next to the DTW.
 *
 * Units used below: "st" = semitones (12 per octave, 1 st ~ 6 % in
 * frequency); "half-st" = half semitones (the display/phone format).
 *
 * HINT (tuning, all constants in intonation.h):
 *   - melody score too harsh with real voices: raise INTO_BAD_DEV_ST (5 -> 6)
 *     and/or INTO_GOOD_DEV_ST (1 -> 1.5);
 *   - "ending should rise" for endings that do rise a little: lower
 *     INTO_END_CHANGE_ST (1.5), or make INTO_END_PART longer;
 *   - "melody not measured" too often: the pitch tracker finds too few voiced
 *     frames; see YIN_THRESHOLD in features.c, or lower INTO_MIN_PAIRS.
 * Re-run tests/host test_intonation after any change.
 */
#include "intonation.h"
#include "compare.h"
#include <math.h>
#include <string.h>

/* Median of the voiced pitch bytes of frames [a, b): a 256-bin histogram is
 * cheaper than sorting and exact for byte values. Returns 0 if none voiced. */
/* (For an even count this returns the lower of the two middle values.) */
static uint8_t median_pitch(const feat_frame_t *f, uint32_t a, uint32_t b)
{
    uint16_t hist[256];
    uint32_t total = 0, acc = 0;
    memset(hist, 0, sizeof hist);
    for (uint32_t i = a; i < b; i++)
        if (f[i].pitch != FEAT_PITCH_NONE) { hist[f[i].pitch]++; total++; }
    if (!total) return 0;
    for (int q = 1; q < 256; q++) {                 /* bin 0 = unvoiced, never filled */
        acc += hist[q];
        if (acc * 2u >= total) return (uint8_t)q;
    }
    return 0;
}

/* Pitch of a frame in semitones relative to the speaker's median, or NAN if
 * unvoiced or implausible (more than INTO_OUTLIER_ST away: an octave jump of
 * the pitch tracker rather than real speech). */
/* NAN is used as "no value" all through this file; test it with isnan(). */
static float rel_st(const feat_frame_t *f, float median_st)
{
    if (f->pitch == FEAT_PITCH_NONE) return NAN;
    float st = feat_pitch_semitones(f->pitch) - median_st;
    return fabsf(st) > INTO_OUTLIER_ST ? NAN : st;
}

/* Semitones -> half-semitone byte for melody_ref/user[], rounded half away
 * from zero. Clamped to -127..127 because -128 is CMP_PITCH_NONE. */
static int8_t to_half_st(float st)
{
    float h = st * 2.0f;
    h = h < -127.0f ? -127.0f : h > 127.0f ? 127.0f : h;
    return (int8_t)(h >= 0.0f ? h + 0.5f : h - 0.5f);
}

/* Least-squares slope of y over x, multiplied by the x span: the change of
 * the fitted line from the first to the last point ("how much did it rise").
 * A regression line is robust against one or two odd frames, unlike a
 * simple last-minus-first. */
/* Running sums for the fit: sx = sum x, sy = sum y, sxx = sum x^2,
 * sxy = sum x*y, n points; x0/x1 = first and last x added (the span).
 * x is the reference frame index (20 ms steps), y is in semitones. */
typedef struct { float sx, sy, sxx, sxy; uint32_t n; float x0, x1; } fit_t;

static void fit_add(fit_t *f, float x, float y)
{
    if (!f->n) f->x0 = x;
    f->x1 = x;
    f->sx += x; f->sy += y; f->sxx += x * x; f->sxy += x * y; f->n++;
}

/* Direction of the fitted line: +1 rises, -1 falls, 0 flat or not enough
 * points (< 5 frames = 100 ms of voiced ending).
 *   slope  = (n*Sxy - Sx*Sy) / (n*Sxx - Sx^2)     (ordinary least squares)
 *   change = slope * (x1 - x0)                    (semitones over the ending)
 * |change| must exceed INTO_END_CHANGE_ST (1.5 st) to count as a rise/fall. */
static int8_t fit_direction(const fit_t *f)
{
    if (f->n < 5u) return 0;                                    /* not enough to say */
    float n = (float)f->n, den = n * f->sxx - f->sx * f->sx;
    if (den <= 0.0f) return 0;
    float slope = (n * f->sxy - f->sx * f->sy) / den;           /* semitones per frame */
    float change = slope * (f->x1 - f->x0);
    return change > INTO_END_CHANGE_ST ? 1 : change < -INTO_END_CHANGE_ST ? -1 : 0;
}

/* Fill the melody fields of *out (see intonation.h for the parameters).
 * Leaves pitch_valid = 0 (and empty contours) when there is too little
 * voiced speech to judge. */
void intonation_analyse(const feat_frame_t *ref, uint32_t nref, uint32_t r0, uint32_t n,
                        const feat_frame_t *user, uint32_t u0, uint32_t m,
                        const uint16_t *uidx, struct cmp_result *out)
{
    out->pitch_valid = 0;
    out->pitch_score = 0;
    out->pitch_dev_st = 0.0f;
    out->end_ref = out->end_user = 0;
    memset(out->melody_ref, (uint8_t)CMP_PITCH_NONE, sizeof out->melody_ref);
    memset(out->melody_user, (uint8_t)CMP_PITCH_NONE, sizeof out->melody_user);
    if (!n || !m) return;

    /* Step 2: each speaker's own reference pitch (median over the speech). */
    /* The median, not the mean: a few octave errors move the mean a lot but
     * the median hardly at all. */
    uint8_t qr = median_pitch(ref, r0, r0 + n), qu = median_pitch(user, u0, u0 + m);
    if (!qr || !qu) return;                                     /* whispered / no voicing */
    float mr = feat_pitch_semitones(qr), mu = feat_pitch_semitones(qu);

    /* Step 4: walk along the reference; the DTW path gives the user frame
     * spoken at the same moment. Accumulate the deviation and, for the last
     * part of the phrase, two regression lines (reference and user). */
    /* Details worth knowing:
     *   - "the ending" is the last 35 % of the reference speech region, in
     *     reference time; the user's line uses the same x axis (reference
     *     frame index), mapped through the DTW path;
     *   - the reference line takes every voiced reference frame there, the
     *     user line only frames where BOTH are voiced (the `continue`s);
     *   - the deviation |sr - su| only counts pairs where both are voiced. */
    float dev_sum = 0.0f;
    uint32_t pairs = 0;
    uint32_t end_from = (uint32_t)((float)n * (1.0f - INTO_END_PART));
    fit_t fr, fu;
    memset(&fr, 0, sizeof fr);
    memset(&fu, 0, sizeof fu);
    for (uint32_t i = 0; i < n; i++) {
        float sr = rel_st(&ref[r0 + i], mr);
        float su = rel_st(&user[uidx[i]], mu);
        if (isnan(sr)) continue;
        if (i >= end_from) fit_add(&fr, (float)i, sr);
        if (isnan(su)) continue;
        if (i >= end_from) fit_add(&fu, (float)i, su);
        dev_sum += fabsf(sr - su);
        pairs++;
    }
    if (pairs < INTO_MIN_PAIRS) return;

    /* Step 5: score and sentence ending. */
    /* score = 100 * (5 - dev) / (5 - 1): dev 1 st -> 100, 3 st -> 50,
     * 5 st -> 0. A deviation below 1 st gives s > 100; it is capped at 100
     * BEFORE the ending penalty, so a wrong ending always costs the full 25
     * points (otherwise dev 0.5 st + wrong ending would give 88, not 75). */
    out->pitch_valid = 1;
    out->pitch_dev_st = dev_sum / (float)pairs;
    float s = 100.0f * (INTO_BAD_DEV_ST - out->pitch_dev_st) / (INTO_BAD_DEV_ST - INTO_GOOD_DEV_ST);
    out->end_ref = fit_direction(&fr);
    out->end_user = fit_direction(&fu);
    if (s > 100.0f) s = 100.0f;                                 /* cap first: see above */
    /* The sentence ending carries the most meaning (question or statement),
     * but it is short, so it hardly moves the average deviation. A wrong
     * ending direction therefore costs a fixed penalty on top. */
    /* Only when the original clearly rises or falls; a flat original ending
     * is never penalised. */
    if (out->end_ref != 0 && out->end_user != out->end_ref) s -= INTO_END_PENALTY;
    out->pitch_score = (uint8_t)(s < 0.0f ? 0.0f : s > 100.0f ? 100.0f : s + 0.5f);

    /* Contours for the display: the same 64 bins as the word timeline, over
     * the whole reference phrase (the trimmed silence stays empty). */
    /* Each bin is the mean of the voiced frames in it, in half-semitones
     * relative to each speaker's median. The user curve is read through
     * uidx[], so it is drawn on the reference time axis and lines up with
     * the original even if the user spoke faster or slower. */
    for (uint32_t bin = 0; bin < CMP_TIMELINE_BINS; bin++) {
        uint32_t a = (bin * nref) / CMP_TIMELINE_BINS, b = ((bin + 1u) * nref) / CMP_TIMELINE_BINS;
        if (b <= a) b = a + 1u;
        float ar = 0.0f, au = 0.0f;
        uint32_t kr = 0, ku = 0;
        for (uint32_t f = a; f < b && f < nref; f++) {
            if (f < r0 || f >= r0 + n) continue;
            float sr = rel_st(&ref[f], mr), su = rel_st(&user[uidx[f - r0]], mu);
            if (!isnan(sr)) { ar += sr; kr++; }
            if (!isnan(su)) { au += su; ku++; }
        }
        if (kr) out->melody_ref[bin] = to_half_st(ar / (float)kr);
        if (ku) out->melody_user[bin] = to_half_st(au / (float)ku);
    }
}

const char *intonation_dir_name(int8_t dir)
{
    return dir > 0 ? "rises" : dir < 0 ? "falls" : "flat";
}
