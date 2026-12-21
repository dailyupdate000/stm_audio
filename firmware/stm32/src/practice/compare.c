/* compare.c -- see compare.h and docs/algorithms.md */
/*
 * The heart of the practice check: "where did the user's attempt differ
 * from the original phrase, and how good was it overall?"
 *
 * Pipeline (numbers match the step comments in compare_run()):
 *   1. trim leading/trailing silence of both recordings (vad.c)
 *   2. subtract each recording's per-band mean (voice / mic colour)
 *   3. map user frames linearly onto the reference length (global speed)
 *   4. banded DTW (dtw.c) to absorb local timing differences
 *   5. per-reference-frame cost along the path -> adaptive threshold ->
 *      frame classes OK / MISMATCH / MISSING / EXTRA
 *   6. group bad frames into at most 8 segments
 *   7. score 0..100
 *   8. 64-bin timeline for the display / phone
 *   9. melody check on the same path (intonation.c)
 *
 * Units: all costs are in the feature units of 0.5 dB (one byte step), so a
 * cost of 9.0 means a mean band difference of 4.5 dB.
 *
 * Memory: ~9 KB of static per-reference-frame arrays (FEAT_MAX_REF = 600
 * frames) in SRAM, plus ~1.1 KB of stack in compare_run(); the 16 KB DTW
 * back-pointer workspace is borrowed from the audio engine (see dtw.c).
 * Runs once per attempt from the main loop (~100-300 ms per practice.h).
 *
 * HINT (debugging a bad score): run `abtool compare ref.wav attempt.wav` on a
 * PC (record with keep_attempts=1). compare_debug() exposes the smoothed
 * per-frame cost s_c[] and the class s_kind[]; compare them with `thr`. If
 * correct attempts get red segments everywhere, the median cost is high
 * (different mic/voice): check the band means and the VAD thresholds first.
 */
#include "compare.h"
#include "dtw.h"
#include "vad.h"
#include "intonation.h"
#include <math.h>
#include <string.h>

/* HINT: tuning. The user-facing knob is `sensitivity` (setting
 * sensitivity_x100, 50..200): it divides thr and hard, so 2.0 halves both
 * thresholds (stricter). Prefer it over editing the constants below, which
 * were tuned together with a sweep over the 12 synthetic cases in tests/host
 * (0 false alarms, 0 misses); re-run that sweep after changing any of them. */
const cmp_config_t cmp_default_config = {
    .sensitivity      = 1.0f,
    .rel_threshold    = 1.6f,       /* 1.6x the typical cost of this attempt */
    .abs_threshold    = 9.0f,       /* 4.5 dB mean band difference (tuned: tests/host sweep) */
    .good_cost        = 4.0f,       /* typical for a correct attempt by another voice */
    .bad_cost         = 14.0f,      /* typical for a wrong sound */
    .min_seg_frames   = 8u,         /* 160 ms: shorter spikes are coarticulation, not errors */
    .merge_gap_frames = 5u,         /* 100 ms */
    .step_penalty     = 2.0f,
    .smooth_radius    = 2u,
};

/* Context shared by the DTW callbacks. Frame ranges after trimming:
 * reference frames r0 .. r0+n-1, user frames u0 .. u0+m-1.
 * mr/mu: per-band means of each range (step 2); thr_r/thr_u: each
 * recording's VAD energy threshold (speech if energy >= thr). */
typedef struct {
    const feat_frame_t *ref, *user;
    uint32_t r0, n, u0, m;
    float    mr[FEAT_BANDS], mu[FEAT_BANDS];
    uint8_t  thr_r, thr_u;
} cmp_ctx_t;

/* per reference frame accumulators */
/* Indexed by trimmed reference frame i (0..n-1), filled by path_fn():
 *   s_csum/s_cnt  sum and count of path-cell distances at row i
 *   s_c           smoothed mean cost (step 5), exported by compare_debug()
 *   s_jof         user index of the path at row i (time-normalised, later
 *                 converted to a real user frame index in step 9)
 *   s_miss        path cells where the reference speaks but the user is silent
 *   s_extra       path cells where the user speaks but the reference is silent
 *   s_kind        frame class (enum cmp_kind) */
static float           s_csum[FEAT_MAX_REF], s_c[FEAT_MAX_REF];
static uint16_t        s_cnt[FEAT_MAX_REF], s_jof[FEAT_MAX_REF];
static uint8_t         s_miss[FEAT_MAX_REF], s_extra[FEAT_MAX_REF];   /* saturate at 255 */
static uint8_t         s_kind[FEAT_MAX_REF];
static uint32_t        s_dbg_n, s_dbg_r0;

/* Step 3, global speed: DTW runs on an n x n grid. Column jp (0..n-1) is a
 * "time-normalised" user position; it maps to the real user frame
 * u0 + floor(jp * m / n). A user who spoke 1.4x slower (m = 1.4 n) is thus
 * squeezed uniformly, and DTW only has to fix the local differences. */
static inline uint32_t umap(const cmp_ctx_t *c, uint32_t jp)
{
    uint32_t j = (uint32_t)(((uint64_t)jp * c->m) / c->n);
    return c->u0 + (j < c->m ? j : c->m - 1u);
}

/*
 * DTW local distance between reference frame i and normalised user column jp.
 *   both silent         -> 1.0 (a cheap, matching pause)
 *   otherwise           -> mean over 20 bands of |(R - mean_R) - (U - mean_U)|
 *   one side silent     -> + 6.0 (= 3 dB) on top, so "talking over a pause"
 *                          or "silent where the original speaks" costs extra
 * Result in 0.5 dB units. A correct attempt by another voice is ~4 (good_cost),
 * a wrong sound ~14 (bad_cost).
 */
static float dist_fn(uint32_t i, uint32_t jp, void *vctx)
{
    const cmp_ctx_t *c = (const cmp_ctx_t *)vctx;
    const feat_frame_t *R = &c->ref[c->r0 + i];
    const feat_frame_t *U = &c->user[umap(c, jp)];
    int rs = R->energy >= c->thr_r, us = U->energy >= c->thr_u;
    if (!rs && !us) return 1.0f;                       /* both silent: matching pause */
    float s = 0.0f;
    for (uint32_t b = 0; b < FEAT_BANDS; b++)
        s += fabsf(((float)R->band[b] - c->mr[b]) - ((float)U->band[b] - c->mu[b]));
    s *= 1.0f / (float)FEAT_BANDS;
    if (rs != us) s += 6.0f;                           /* one speaks, the other does not */
    return s;
}

/* DTW path callback: called once per path cell, from the end back to (0,0).
 * Accumulates, per reference frame i, the distances and the speech/silence
 * disagreements of all user columns the path visits on row i (several when
 * the user was slower there, i.e. LEFT steps). */
static void path_fn(uint32_t i, uint32_t jp, int step, float d, void *vctx)
{
    const cmp_ctx_t *c = (const cmp_ctx_t *)vctx;
    (void)step;
    const feat_frame_t *R = &c->ref[c->r0 + i];
    const feat_frame_t *U = &c->user[umap(c, jp)];
    int rs = R->energy >= c->thr_r, us = U->energy >= c->thr_u;
    s_csum[i] += d;
    s_cnt[i]++;
    if (rs && !us && s_miss[i] < 255u) s_miss[i]++;
    if (!rs && us && s_extra[i] < 255u) s_extra[i]++;
    s_jof[i] = (uint16_t)jp;                           /* backtrack runs backwards: ends at smallest j */
}

/* Mean of each band over frames s .. e-1 (the speech region). Subtracting it
 * is cepstral mean normalisation in the log-mel domain: a different voice,
 * microphone or room adds a roughly constant dB offset per band, which this
 * removes. Requires e > s (guaranteed by vad_trim()). */
static void band_means(const feat_frame_t *f, uint32_t s, uint32_t e, float *mean)
{
    for (uint32_t b = 0; b < FEAT_BANDS; b++) {
        float acc = 0.0f;
        for (uint32_t i = s; i < e; i++) acc += (float)f[i].band[b];
        mean[b] = acc / (float)(e - s);
    }
}

/* Median of c[i] over speech frames only, via a histogram in 0.25 steps
 * (0 .. 63.75), so no sorting and no extra array is needed. Costs above
 * 63.75 land in the last bin, which is fine for a median. */
static float median_cost(const float *c, const uint8_t *speech, uint32_t n)
{
    uint16_t hist[256];
    uint32_t total = 0;
    memset(hist, 0, sizeof hist);
    for (uint32_t i = 0; i < n; i++) {
        if (!speech[i]) continue;
        int q = (int)(c[i] * 4.0f + 0.5f);
        hist[AB_CLAMP(q, 0, 255)]++;
        total++;
    }
    if (!total) return 0.0f;
    uint32_t acc = 0;
    for (int q = 0; q < 256; q++) {
        acc += hist[q];
        if (acc * 2u >= total) return (float)q / 4.0f;
    }
    return 64.0f;                                      /* not reached: acc ends at total */
}

/* For abtool / host tests: the last run's smoothed cost and frame classes,
 * indexed from the trimmed start (ref_offset = r0 frames into the phrase). */
void compare_debug(const float **cost, const uint8_t **kind, uint32_t *n, uint32_t *ref_offset)
{
    *cost = s_c; *kind = s_kind; *n = s_dbg_n; *ref_offset = s_dbg_r0;
}

const char *cmp_kind_name(uint8_t kind)
{
    switch (kind) {
    case CMP_MISMATCH: return "different";
    case CMP_MISSING:  return "missing";
    case CMP_EXTRA:    return "extra";
    case CMP_SILENCE:  return "pause";
    default:           return "ok";
    }
}

/* A candidate error segment: trimmed reference frames s .. e-1, its kind and
 * its weight (how far, on average, its cost exceeds the threshold). */
typedef struct { uint32_t s, e; uint8_t kind; float weight; } cand_t;

/*
 * Compare the user's attempt with the reference phrase.
 *   ref, nref:   reference feature frames (the whole played phrase)
 *   user, nuser: the user's recorded frames
 *   cfg:         tuning, NULL = cmp_default_config
 *   out:         result (cleared first). Segment times: reference ms from the
 *                start of the phrase, user ms from the start of the recording.
 * Returns out->status (CMP_OK, CMP_NO_SPEECH_USER, CMP_NO_SPEECH_REF,
 * CMP_ERROR). Side effects: overwrites the static per-frame arrays, needs the
 * DTW workspace (dtw_set_workspace) on the target.
 */
int compare_run(const feat_frame_t *ref, uint32_t nref,
                const feat_frame_t *user, uint32_t nuser,
                const cmp_config_t *cfg, cmp_result_t *out)
{
    cmp_ctx_t c;
    uint8_t speech[FEAT_MAX_REF];                      /* 1 = reference frame i is speech */
    memset(out, 0, sizeof *out);
    if (!cfg) cfg = &cmp_default_config;
    if (nref > FEAT_MAX_REF) nref = FEAT_MAX_REF;

    /* 1. trim silence */
    /* Each recording gets its own energy threshold from its own histogram,
     * so a quiet microphone or a loud room does not matter. */
    uint32_t r0, r1, u0, u1;
    c.thr_r = vad_threshold(ref, nref);
    c.thr_u = vad_threshold(user, nuser);
    if (!nref || !vad_trim(ref, nref, c.thr_r, &r0, &r1)) { out->status = CMP_NO_SPEECH_REF; return out->status; }
    if (!nuser || !vad_trim(user, nuser, c.thr_u, &u0, &u1)) { out->status = CMP_NO_SPEECH_USER; return out->status; }

    c.ref = ref;  c.r0 = r0; c.n = r1 - r0;
    c.user = user; c.u0 = u0; c.m = u1 - u0;
    /* > 1: the user took longer than the original (practice.c shows the
     * inverse, "you 0.71x"). */
    out->speed_ratio = (float)c.m / (float)c.n;
    out->ref_speech_ms = c.n * FEAT_MS_PER_FRAME;
    out->ref_speech_start_ms = r0 * FEAT_MS_PER_FRAME;      /* lead-in trimmed by the VAD */
    out->user_speech_ms = c.m * FEAT_MS_PER_FRAME;

    s_dbg_n = c.n; s_dbg_r0 = r0;

    /* 2. mean normalisation per band */
    band_means(ref, r0, r1, c.mr);
    band_means(user, u0, u1, c.mu);

    /* 3+4. DTW on (n x n): user index jp is time-normalised to the reference */
    memset(s_csum, 0, c.n * sizeof(float));
    memset(s_cnt, 0, c.n * sizeof(uint16_t));
    memset(s_miss, 0, c.n);
    memset(s_extra, 0, c.n);
    /* Band radius n/6 (about +-17 % local timing slack), at least 15 frames
     * (0.3 s) for short phrases, at most 120 (2.4 s). dtw_align() may shrink
     * it further to fit its 64 K-cell workspace (600 frames -> R <= 54). */
    uint32_t radius = AB_CLAMP(c.n / 6u, 15u, 120u);
    float total = dtw_align(c.n, c.n, radius, cfg->step_penalty, dist_fn, &c, path_fn, &c);
    if (total < 0.0f) { out->status = CMP_ERROR; return out->status; }

    /* 5. per-frame cost, smoothed over 5 frames */
    /* (5 = 2 * smooth_radius + 1.) Each frame's mean cost is s_csum / s_cnt;
     * the smoothing loop averages those means over +-smooth_radius frames
     * straight into s_c[]. Every row i has at least one path cell (the path
     * is monotonic and visits every row), so s_cnt[i] >= 1 in practice. */
    uint32_t n = c.n, nspeech = 0;
    float cost_on_speech = 0.0f;
    for (uint32_t i = 0; i < n; i++)
        speech[i] = ref[r0 + i].energy >= c.thr_r;
    for (uint32_t i = 0; i < n; i++) {
        float acc = 0.0f; uint32_t k = 0;
        for (int d = -(int)cfg->smooth_radius; d <= (int)cfg->smooth_radius; d++) {
            int64_t idx = (int64_t)i + d;
            if (idx >= 0 && idx < (int64_t)n) { acc += s_csum[idx] / (float)AB_MAX(s_cnt[idx], 1u); k++; }
        }
        s_c[i] = acc / (float)k;
        if (speech[i]) { cost_on_speech += s_c[i]; nspeech++; }
    }
    if (!nspeech) { out->status = CMP_NO_SPEECH_REF; return out->status; }
    out->mean_cost = cost_on_speech / (float)nspeech;

    /* Threshold:  thr = max(1.6 * median cost on speech, 9.0) / sensitivity
     *   - the relative part adapts to this speaker/mic: a uniformly
     *     "different" voice raises the median, so not everything turns red;
     *   - the absolute floor (4.5 dB) stops a near-perfect attempt, whose
     *     median is tiny, from reporting noise as errors;
     *   - hard (14 / sensitivity): above this a frame is always wrong, even
     *     if the whole attempt is bad and the median is high. */
    float sens = AB_CLAMP(cfg->sensitivity, 0.25f, 4.0f);
    float base = median_cost(s_c, speech, n);
    float thr  = AB_MAX(base * cfg->rel_threshold, cfg->abs_threshold) / sens;
    float hard = cfg->bad_cost / sens;                  /* always bad above this */

    /* Classify each reference frame. "Most" = more than half of the path
     * cells on this row (cnt is capped at 255 like the saturating counters).
     *   speech in ref:  MISSING if the user was silent at most of them,
     *                   else MISMATCH if the cost is too high;
     *   pause in ref:   EXTRA if the user spoke at most of them and the cost
     *                   is above thr. */
    for (uint32_t i = 0; i < n; i++) {
        uint8_t k = CMP_OK_FRAME;
        uint32_t cnt = AB_MAX(s_cnt[i], 1u);
        if (speech[i]) {
            if ((uint32_t)s_miss[i] * 2u > AB_MIN(cnt, 255u))                 k = CMP_MISSING;
            else if (s_c[i] > thr || s_c[i] > hard)    k = CMP_MISMATCH;
        } else if ((uint32_t)s_extra[i] * 2u > AB_MIN(cnt, 255u) && s_c[i] > thr) {
            k = CMP_EXTRA;
        }
        s_kind[i] = k;
    }

    /* 6. group bad frames into segments */
    /* From each bad frame, extend the segment while the gap of OK frames
     * since the last bad one is at most merge_gap_frames (100 ms). The
     * segment ends after its last bad frame. Its kind is a majority vote
     * (ties go to MISMATCH, then MISSING). Segments shorter than
     * min_seg_frames (160 ms) are dropped: a single phoneme slip or a
     * coarticulation blip is usually a false alarm. */
    cand_t cand[32];
    uint32_t ncand = 0, i = 0;
    while (i < n) {
        if (s_kind[i] == CMP_OK_FRAME) { i++; continue; }
        uint32_t s = i, e = i + 1u, last_bad = i;
        for (uint32_t j = i + 1u; j < n; j++) {
            if (s_kind[j] != CMP_OK_FRAME) { last_bad = j; e = j + 1u; }
            else if (j - last_bad > cfg->merge_gap_frames) break;
        }
        uint32_t votes[4] = { 0, 0, 0, 0 };
        float excess = 0.0f;
        for (uint32_t j = s; j < e; j++) {
            votes[s_kind[j] & 3u]++;
            excess += AB_MAX(s_c[j] - thr, 0.0f);
        }
        uint8_t kind = CMP_MISMATCH;
        if (votes[CMP_MISSING] > votes[kind]) kind = CMP_MISSING;
        if (votes[CMP_EXTRA] > votes[kind])   kind = CMP_EXTRA;
        /* weight = mean excess over thr, relative to thr (0 = just at the
         * threshold, 1 = cost twice the threshold); MISSING gets +1 because
         * a skipped word matters more than a slightly off sound. If more than
         * 32 candidates appear, the rest are dropped like short ones. */
        if (e - s >= cfg->min_seg_frames && ncand < AB_ARRAY_LEN(cand)) {
            cand[ncand].s = s;
            cand[ncand].e = e;
            cand[ncand].kind = kind;
            cand[ncand].weight = excess / (thr * (float)(e - s)) + (kind == CMP_MISSING ? 1.0f : 0.0f);
            ncand++;
        } else {
            for (uint32_t j = s; j < e; j++) s_kind[j] = CMP_OK_FRAME;   /* too short: ignore */
        }
        i = e;
    }

    /* keep the CMP_MAX_SEGMENTS most important ones, then sort by time */
    /* Importance = weight * length; repeatedly remove the least important
     * (swap-with-last, so the order is lost, hence the sort afterwards). */
    while (ncand > CMP_MAX_SEGMENTS) {
        uint32_t w = 0;
        for (uint32_t k = 1; k < ncand; k++)
            if (cand[k].weight * (float)(cand[k].e - cand[k].s) < cand[w].weight * (float)(cand[w].e - cand[w].s)) w = k;
        for (uint32_t j = cand[w].s; j < cand[w].e; j++) s_kind[j] = CMP_OK_FRAME;
        cand[w] = cand[--ncand];
    }
    for (uint32_t a = 1; a < ncand; a++)                 /* insertion sort by start */
        for (uint32_t b2 = a; b2 > 0 && cand[b2 - 1u].s > cand[b2].s; b2--) {
            cand_t t = cand[b2]; cand[b2] = cand[b2 - 1u]; cand[b2 - 1u] = t;
        }

    /* Segment times. Reference: frame index * 20 ms from the phrase start
     * (r0 adds back the trimmed lead-in). User: the path's user frame at the
     * segment's first and last reference frame. s_jof holds the SMALLEST
     * user column of each row; within one row the path only moves sideways
     * (LEFT steps), so its cells are the contiguous columns
     * s_jof[i] .. s_jof[i] + s_cnt[i] - 1. The user end uses the LARGEST
     * column of the last row, so a user who lingered there (said the wrong
     * sound longer) gets all of it in "listen to yourself", at no extra RAM.
     * Severity 1..3 from the weight (< 0.3 light, < 0.8 medium, else strong). */
    uint32_t bad_frames = 0;
    for (uint32_t k = 0; k < ncand; k++) {
        cmp_segment_t *sg = &out->seg[k];
        sg->ref_start_ms  = (r0 + cand[k].s) * FEAT_MS_PER_FRAME;
        sg->ref_end_ms    = (r0 + cand[k].e) * FEAT_MS_PER_FRAME;
        sg->user_start_ms = umap(&c, s_jof[cand[k].s]) * FEAT_MS_PER_FRAME;
        sg->user_end_ms   = (umap(&c, s_jof[cand[k].e - 1u] + AB_MAX(s_cnt[cand[k].e - 1u], 1u) - 1u) + 1u) * FEAT_MS_PER_FRAME;
        sg->kind          = cand[k].kind;
        sg->severity      = (uint8_t)(cand[k].weight < 0.3f ? 1 : cand[k].weight < 0.8f ? 2 : 3);
        for (uint32_t j = cand[k].s; j < cand[k].e; j++) bad_frames += speech[j];
    }
    out->n_seg = (uint8_t)ncand;

    /* 7. score */
    /*   good_frac = share of reference speech frames NOT inside a reported
     *               segment ("how much was right");
     *   quality   = mean cost mapped linearly: good_cost (4) -> 1,
     *               bad_cost (14) -> 0 ("how close overall"), so a complete
     *               but heavily accented attempt does not reach 100;
     *   score     = 100 * (0.6 good_frac + 0.4 quality), rounded.
     * Example: no segments, mean cost 6 -> 100 * (0.6 + 0.4 * 0.8) = 92. */
    float good_frac = 1.0f - (float)bad_frames / (float)nspeech;
    float quality = (cfg->bad_cost - out->mean_cost) / (cfg->bad_cost - cfg->good_cost);
    quality = AB_CLAMP(quality, 0.0f, 1.0f);
    good_frac = AB_CLAMP(good_frac, 0.0f, 1.0f);
    out->score = (uint8_t)(100.0f * (0.6f * good_frac + 0.4f * quality) + 0.5f);

    /* 8. timeline over the whole reference phrase (including trimmed edges) */
    /* Each of the 64 bins covers nref/64 frames (at least one). A bin shows
     * the worst thing in it: MISSING > MISMATCH > EXTRA > OK (speech) >
     * SILENCE (pause, or outside the trimmed range). */
    for (uint32_t bin = 0; bin < CMP_TIMELINE_BINS; bin++) {
        uint32_t a = (bin * nref) / CMP_TIMELINE_BINS, b = ((bin + 1u) * nref) / CMP_TIMELINE_BINS;
        if (b <= a) b = a + 1u;
        uint8_t v = CMP_SILENCE;
        for (uint32_t f = a; f < b && f < nref; f++) {
            if (f < r0 || f >= r1) continue;
            uint8_t k = s_kind[f - r0];
            if (k == CMP_MISSING) { v = CMP_MISSING; break; }
            if (k == CMP_MISMATCH) v = CMP_MISMATCH;
            else if (k == CMP_EXTRA && v != CMP_MISMATCH) v = CMP_EXTRA;
            else if (v == CMP_SILENCE && speech[f - r0]) v = CMP_OK_FRAME;
        }
        out->timeline[bin] = v;
    }

    /* 9. intonation. s_jof[i] holds the time-normalised user index of the
     * DTW path at reference frame i; turn it into a real user frame index
     * (umap) so intonation.c can read the user's pitch at that moment. The
     * segment times above have already used s_jof, so it can be reused. */
    for (uint32_t k = 0; k < n; k++) s_jof[k] = (uint16_t)umap(&c, s_jof[k]);
    intonation_analyse(ref, nref, r0, n, user, u0, u1 - u0, s_jof, out);

    out->status = CMP_OK;
    return CMP_OK;
}
