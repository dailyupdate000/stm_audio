/*
 * vad.h -- voice activity detection.
 *
 * 1) Offline, on feature frames (practice comparison):
 *      thr = vad_threshold(frames, n);
 *      vad_trim(frames, n, thr, &start, &end);   // speech region [start, end)
 *
 * 2) Live phrase tracker on the playing audio (any sample rate). Finds the
 *    pauses between sentences so the user can jump phrase by phrase and
 *    practise "the sentence I just heard":
 *      phrase_init(&pt, 44100);
 *      n = phrase_feed(&pt, mono, frames, evts, 4);   // PHRASE_START / PHRASE_END
 */
#ifndef VAD_H
#define VAD_H

#include "platform.h"
#include "features.h"

uint8_t vad_threshold(const feat_frame_t *f, uint32_t n);
int     vad_is_speech(const feat_frame_t *f, uint8_t thr);
/* Returns 1 and the speech region if speech was found, else 0. */
int     vad_trim(const feat_frame_t *f, uint32_t n, uint8_t thr, uint32_t *start, uint32_t *end);

/* ---- live phrase tracker ---- */
enum { PHRASE_EVT_START = 1, PHRASE_EVT_END = 2 };

typedef struct {
    uint8_t  type;
    uint64_t pos;                   /* source frame index */
} phrase_evt_t;

typedef struct {
    uint32_t fs, block;             /* block = 20 ms in samples */
    float    acc;
    uint32_t acc_n;
    uint64_t pos;                   /* frames consumed so far */
    float    noise_db;
    int      in_speech;
    uint32_t run_loud, run_quiet, speech_blocks;
    uint64_t loud_start, quiet_start, phrase_start;
    /* tunables (blocks of 20 ms) */
    uint32_t min_pause, min_phrase, max_phrase;
    float    margin_db;             /* speech = noise floor + margin */
} phrase_tracker_t;

void phrase_init(phrase_tracker_t *pt, uint32_t fs);
void phrase_set_pos(phrase_tracker_t *pt, uint64_t pos);   /* after a seek */
int  phrase_feed(phrase_tracker_t *pt, const int16_t *mono, uint32_t n,
                 phrase_evt_t *evts, int max_evts);

#endif
