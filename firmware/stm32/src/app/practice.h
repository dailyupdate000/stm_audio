/*
 * practice.h -- shadowing practice: listen -> repeat -> see what was wrong.
 *
 *   LISTEN     the current phrase of the file is played (at the chosen speed)
 *   YOUR TURN  beep + double vibration
 *   RECORD     the user repeats it; stops by itself after a short silence
 *   ANALYZE    compare (practice/compare.c), ~100-300 ms
 *   RESULT     score, timeline with the wrong parts, list of segments
 *
 * From RESULT the user can: replay each wrong part of the original, listen
 * to their own attempt, retry, or go to the next phrase, and switch between
 * the WORDS view (what was wrong) and the MELODY view (intonation: the pitch
 * contours of the original and of the user, and whether the sentence ending
 * should rise or fall). If Bluetooth is the output, the headset is switched
 * to HFP (needed for its microphone) during practice and back to A2DP after.
 *
 * Which part of the file is "the phrase"? (picture: docs/images/phrase_choice.svg)
 *   1. an A-B range, if one is set (the user chose it exactly);
 *   2. otherwise the subtitle line at the current position, if the file has
 *      subtitles (exact sentence boundaries written by a person);
 *   3. otherwise the phrase found by the pause detector (practice/vad.c).
 * NEXT / PREV move by subtitle line or by detected phrase in the same way.
 * Review (practice/review.h) starts practice on an exact logged range.
 */
#ifndef PRACTICE_H
#define PRACTICE_H

#include <stdint.h>
#include "compare.h"
#include "subtitle.h"

typedef enum {
    PR_IDLE = 0, PR_PREPARE, PR_LISTEN, PR_YOURTURN, PR_RECORD, PR_ANALYZE,
    PR_RESULT, PR_REPLAY_REF, PR_REPLAY_USER
} pr_state_t;

typedef enum { PHRASE_AUTO = 0, PHRASE_SUBTITLE, PHRASE_AB, PHRASE_REVIEW } phrase_src_t;
typedef enum { PRV_WORDS = 0, PRV_MELODY } pr_view_t;

void                practice_start(void);         /* on the phrase at the current position */
void                practice_start_range(uint32_t start_ms, uint32_t end_ms, phrase_src_t src);
phrase_src_t        practice_phrase_source(void);
pr_view_t           practice_view(void);
void                practice_toggle_view(void);   /* result: words <-> melody */
void                practice_stop(void);          /* back to normal playback */
void                practice_process(void);       /* main loop */
pr_state_t          practice_state(void);
const char         *practice_state_text(void);
const cmp_result_t *practice_result(void);        /* valid in PR_RESULT */
int                 practice_selected(void);      /* selected segment, -1 = none */
void                practice_select(int delta);
void                practice_retry(void);
void                practice_next_phrase(void);
void                practice_prev_phrase(void);
void                practice_replay_ref(void);    /* whole reference phrase */
void                practice_replay_segment(void);/* selected wrong part (reference) */
void                practice_replay_next_error(void);
void                practice_listen_self(void);   /* own attempt (selected part or all) */
void                practice_phrase(uint32_t *start_ms, uint32_t *end_ms);
void                practice_send_last_result(void); /* to the phone app again (it just connected) */

/* Which WORDS were wrong (valid in PR_RESULT). Needs a subtitle line that
 * covers the phrase: the line's words get times (exact from word time tags,
 * else estimated, see subtitle.h) and every MISMATCH / MISSING segment marks
 * the words it overlaps. NULL when the phrase has no subtitle words; the
 * timeline is shown instead. */
const sub_words_t  *practice_words(void);
uint8_t             practice_word_bad(int k);     /* 0 ok, 1..3 severity */
/* Words covered by segment seg: 1 + first/last index, 0 if none (EXTRA). */
int                 practice_segment_words(int seg, int *first, int *last);

#endif
