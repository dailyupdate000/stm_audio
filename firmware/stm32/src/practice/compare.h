/*
 * compare.h -- compare a user's spoken attempt with the reference phrase.
 *
 *   cmp_result_t r;
 *   compare_run(ref, nref, user, nuser, &cmp_default_config, &r);
 *   r.score          0..100
 *   r.seg[k]         incorrect parts, in reference AND user time (ms)
 *   r.timeline[64]   per-bin status, drawn as a bar on the OLED
 *
 * Steps (see docs/algorithms.md for the full explanation):
 *   1. trim silence (VAD) on both sides
 *   2. per-band mean normalisation (removes microphone / voice colour)
 *   3. linear time normalisation of the user to the reference length
 *      (absorbs the global speed difference, e.g. user at 0.7x or 1.4x)
 *   4. banded DTW (absorbs local speed differences)
 *   5. per-reference-frame cost along the path -> adaptive threshold ->
 *      segments of type MISMATCH / MISSING / EXTRA
 *   6. score (words)
 *   7. intonation: the pitch contours are compared along the same DTW path
 *      (practice/intonation.c) -> pitch_score, sentence ending, melody[]
 */
#ifndef COMPARE_H
#define COMPARE_H

#include "platform.h"
#include "features.h"

#define CMP_MAX_SEGMENTS  8u
#define CMP_TIMELINE_BINS 64u

enum cmp_status {
    CMP_OK = 0,
    CMP_NO_SPEECH_USER = 1,     /* user said nothing / mic not working */
    CMP_NO_SPEECH_REF  = 2,     /* reference phrase is silence / music only */
    CMP_ERROR          = 3,
};

enum cmp_kind {                 /* also used in timeline[] */
    CMP_OK_FRAME  = 0,
    CMP_MISMATCH  = 1,          /* sounds different: wrong word / pronunciation */
    CMP_MISSING   = 2,          /* reference has speech, user was silent        */
    CMP_EXTRA     = 3,          /* user spoke where the reference is silent     */
    CMP_SILENCE   = 4,          /* timeline only: pause in the reference        */
};

typedef struct {
    uint32_t ref_start_ms, ref_end_ms;      /* relative to start of reference phrase */
    uint32_t user_start_ms, user_end_ms;    /* relative to start of user recording   */
    uint8_t  kind;                          /* enum cmp_kind                         */
    uint8_t  severity;                      /* 1 light .. 3 strong                   */
} cmp_segment_t;

#define CMP_PITCH_NONE  (-128)          /* melody bin without voiced speech */

typedef struct cmp_result {
    uint8_t  status;                        /* enum cmp_status */
    uint8_t  score;                         /* 0..100          */
    uint8_t  n_seg;
    cmp_segment_t seg[CMP_MAX_SEGMENTS];
    float    speed_ratio;                   /* user duration / reference duration */
    float    mean_cost;                     /* average distance on speech (0.5 dB units) */
    uint32_t ref_speech_ms, user_speech_ms;
    uint32_t ref_speech_start_ms;           /* where speech starts in the reference phrase */
    uint8_t  timeline[CMP_TIMELINE_BINS];   /* enum cmp_kind per bin, over the reference */

    /* ---- intonation (melody), filled by intonation_analyse() ---- */
    uint8_t  pitch_valid;                   /* 0: too little voiced speech to judge   */
    uint8_t  pitch_score;                   /* 0..100                                 */
    float    pitch_dev_st;                  /* mean |difference| in semitones         */
    int8_t   end_ref, end_user;             /* sentence ending: +1 rise, -1 fall, 0 flat */
    /* contours over the same 64 bins as timeline[], half-semitones relative to
     * each speaker's median pitch, CMP_PITCH_NONE where unvoiced */
    int8_t   melody_ref[CMP_TIMELINE_BINS];
    int8_t   melody_user[CMP_TIMELINE_BINS];
} cmp_result_t;

typedef struct {
    float sensitivity;          /* 0.5 (lenient) .. 2.0 (strict), default 1.0     */
    float rel_threshold;        /* bad if cost > baseline * rel_threshold         */
    float abs_threshold;        /* ... and cost > abs_threshold (0.5 dB units)    */
    float good_cost, bad_cost;  /* score mapping of mean cost                     */
    uint32_t min_seg_frames;    /* shortest reported segment (20 ms frames)       */
    uint32_t merge_gap_frames;  /* merge segments closer than this                */
    float step_penalty;         /* DTW non-diagonal penalty                       */
    uint32_t smooth_radius;     /* cost smoothing: +- frames                      */
} cmp_config_t;

extern const cmp_config_t cmp_default_config;

int compare_run(const feat_frame_t *ref, uint32_t nref,
                const feat_frame_t *user, uint32_t nuser,
                const cmp_config_t *cfg, cmp_result_t *out);

const char *cmp_kind_name(uint8_t kind);
/* Last run's smoothed per-frame cost and class (for abtool -v / tuning). */
void compare_debug(const float **cost, const uint8_t **kind, uint32_t *n, uint32_t *ref_offset);

#endif
