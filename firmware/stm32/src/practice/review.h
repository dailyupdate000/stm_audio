/*
 * review.h -- "Review": which phrases should I practise again today?
 *
 * Every practice attempt is already logged in /AUDIOBUDDY/stats.csv (file,
 * phrase position, score, date). This module reads that log and applies the
 * LEITNER spaced-repetition rule (the paper flash-card box system, picture:
 * docs/images/review_leitner.svg):
 *
 *   - every phrase has a "box" = how many times in a row it was PASSED
 *     (score >= pass_score and no wrong parts, as on the device). A failed
 *     attempt puts it back in box 0.
 *   - box 0 is due again at once, box 1 after 1 day, box 2 after 2 days,
 *     box 3 after 4 days, box 4 after 8 days... (interval doubles).
 *   - Review lists the due phrases, weakest box first, then lowest score.
 *
 * So a phrase you keep getting wrong comes back every session, and one you
 * know well only now and then: practice time goes where it is needed.
 *
 * The log can be long (thousands of lines), so it is read in small steps from
 * the main loop (review_step()) and summarised in a fixed table of
 * REVIEW_TABLE phrases; when the table is full the best-known phrase is
 * dropped. Only a 16-character name and the log position of each phrase
 * are kept; the full path is read back when the user picks one.
 *
 * Hardware-free (afile.h), tested in tests/host.
 */
#ifndef REVIEW_H
#define REVIEW_H

#include "platform.h"
#include "afile.h"

#define REVIEW_TABLE   32u              /* phrases tracked while reading the log */
#define REVIEW_MAX     16u              /* due phrases shown                     */
#define REVIEW_MAX_BOX 7u

typedef struct {
    uint32_t key;                       /* hash of the file path                 */
    uint32_t start_ms;                  /* phrase position in the file           */
    uint16_t len_ms;
    uint16_t last_day;                  /* days since 2000-01-01                 */
    uint8_t  last_score, best_score;
    uint8_t  box;                       /* Leitner box = passes in a row         */
    uint8_t  attempts;
    uint32_t line_off;                  /* newest log line, to recover the path  */
    char     name[16];                  /* file name for the list (shortened)    */
} review_item_t;

typedef struct {
    afile_t       f;
    int           busy, done;
    uint32_t      pos, line_off, line_len;
    char          line[192];
    uint8_t       chunk[128];
    uint16_t      today;
    uint8_t       pass_score;
    review_item_t item[REVIEW_TABLE];
    uint32_t      n;
    uint8_t       due[REVIEW_MAX];      /* indexes into item[], most urgent first */
    uint32_t      n_due;
} review_t;

/* Days since 2000-01-01 for a calendar date (valid 2000..2178). */
uint16_t review_day_number(uint32_t year, uint32_t month, uint32_t day);
/* Days until a phrase in this box is due again: 0, 1, 2, 4, 8 ... */
uint32_t review_interval_days(uint8_t box);

/* Start reading the log. Returns 0 if it could be opened. */
int  review_begin(review_t *r, const char *stats_path, uint16_t today, uint8_t pass_score);
/* Read the next piece; returns 1 while busy, 0 when the due list is ready. */
int  review_step(review_t *r);
/* Full path of item i (reads its log line again). 0 = ok. */
int  review_item_path(const char *stats_path, const review_item_t *it, char *out, uint32_t cap);

#endif
