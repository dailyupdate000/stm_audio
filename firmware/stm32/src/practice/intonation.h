/*
 * intonation.h -- compare the MELODY (pitch contour) of the user's attempt
 * with the reference phrase.
 *
 * Why: the word comparison (compare.c) checks WHAT was said, using spectral
 * envelopes that ignore pitch on purpose. Intonation is the other half of
 * sounding natural:
 *   - "You're coming?" rises at the end, "You're coming." falls;
 *   - stressed syllables are higher;
 *   - in tone languages (Mandarin ma1/ma3, Vietnamese) pitch changes the word.
 *
 * How (details and pictures: docs/algorithms.md section 4.10):
 *
 *   1. Every 20 ms frame already carries a pitch estimate (features.c, YIN).
 *   2. Speaker normalisation: each contour is expressed in SEMITONES relative
 *      to that speaker's own median pitch. A man imitating a woman's melody
 *      at half her frequency gets the same contour.
 *   3. Octave-error guard: values more than 9 semitones from the median are
 *      treated as unvoiced (YIN occasionally jumps an octave).
 *   4. Time alignment comes for free: compare.c's DTW path tells, for every
 *      reference frame, which user frame was said at that moment. The two
 *      contours are compared point by point along that path, so a slower or
 *      faster speaker is no problem.
 *   5. Outputs
 *        pitch_score  100 when the mean deviation is <= 1 semitone,
 *                       0 when it is >= 5 semitones, linear in between,
 *                     minus 25 if the sentence ending goes the wrong way;
 *        end_ref/user direction of the sentence ending (last 35 % of the
 *                     phrase): +1 rises, -1 falls, 0 flat (|change| < 1.5 st);
 *        melody_ref/user[64]  contours for the display and the phone app.
 *
 * Hardware-free: builds on the PC for tests/host and tools/abtool.
 */
#ifndef INTONATION_H
#define INTONATION_H

#include "platform.h"
#include "features.h"

struct cmp_result;              /* compare.h */

#define INTO_MIN_PAIRS       10u        /* 200 ms of voiced speech on both sides    */
#define INTO_OUTLIER_ST      9.0f       /* octave-error guard                        */
#define INTO_GOOD_DEV_ST     1.0f       /* deviation that still scores 100           */
#define INTO_BAD_DEV_ST      5.0f       /* deviation that scores 0                   */
#define INTO_END_PART        0.35f      /* "sentence ending" = last 35 % of speech   */
#define INTO_END_CHANGE_ST   1.5f       /* rise / fall needs at least this change    */
#define INTO_END_PENALTY     25.0f      /* score points for a wrong sentence ending  */

/*
 * ref       reference frames, the whole phrase (nref frames)
 * r0, n     the speech region used by compare.c: ref frames r0 .. r0+n-1
 * user      user frames
 * u0, m     the user's speech region
 * uidx[i]   user frame aligned to reference frame r0+i (from the DTW path)
 * out       fills the pitch_* / end_* / melody_* fields of the result
 */
void intonation_analyse(const feat_frame_t *ref, uint32_t nref, uint32_t r0, uint32_t n,
                        const feat_frame_t *user, uint32_t u0, uint32_t m,
                        const uint16_t *uidx, struct cmp_result *out);

/* "rises" / "falls" / "flat" for the UI */
const char *intonation_dir_name(int8_t dir);

#endif
