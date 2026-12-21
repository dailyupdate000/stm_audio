/* vad.c -- see vad.h */
/*
 * Two independent voice-activity detectors:
 *
 * 1) Offline, on finished feature frames (compare.c, step 1). Each recording
 *    gets its OWN energy threshold from percentiles of its own energy
 *    histogram, so the original (studio, loud) and the attempt (headset,
 *    quiet, room noise) are both cut correctly. vad_trim() then removes the
 *    leading and trailing silence. Energies are feature bytes: 0.5 dB per
 *    step, q = (dB + 100) * 2, so "24" below means 12 dB.
 *
 * 2) Live phrase tracker on the playing audio (audio engine, main loop).
 *    20 ms blocks, an adaptive noise floor, and a small state machine that
 *    reports PHRASE_EVT_START / PHRASE_EVT_END. Used for PREV/NEXT by
 *    sentence, gap mode, and to find "the phrase" to practise.
 *
 * Memory: offline part uses ~0.5 KB of stack (histogram), no statics; the
 * tracker keeps all its state in phrase_tracker_t (< 100 bytes).
 */
#include "vad.h"
#include <math.h>
#include <string.h>

/* ---------------- offline VAD on feature frames ------------------------- */

/* Energy byte at percentile `pct` (0..100) of n frames, via a histogram:
 * the smallest q such that more than n * pct / 100 frames are <= q. */
static uint8_t percentile(const feat_frame_t *f, uint32_t n, uint32_t pct)
{
    uint16_t hist[256];
    memset(hist, 0, sizeof hist);
    for (uint32_t i = 0; i < n; i++) hist[f[i].energy]++;
    uint32_t target = (n * pct) / 100u, acc = 0;
    for (uint32_t q = 0; q < 256u; q++) {
        acc += hist[q];
        if (acc > target) return (uint8_t)q;
    }
    return 255;
}

/*
 * Speech/silence energy threshold for one recording (feature-byte units).
 *   noise = 10th percentile (the quiet parts), peak = 95th (loud speech,
 *   ignoring the top 5 % of clicks and plosive bursts).
 *   Normal case: thr = max(noise + 12 dB, peak - 35 dB, -60 dB), <= 254.
 *     "noise + 12 dB" must be clearly above the floor; "peak - 35 dB" stops a
 *     very quiet floor (digital silence) from making breaths count as speech.
 *   Less than 12 dB between them: the recording is either all speech (a
 *   tightly cut phrase: threshold just under the floor, so everything counts)
 *   or all silence (peak below -50 dB: 255, so nothing counts).
 * Returns 255 for n == 0.
 */
uint8_t vad_threshold(const feat_frame_t *f, uint32_t n)
{
    if (n == 0) return 255;
    int noise = percentile(f, n, 10);
    int peak  = percentile(f, n, 95);
    int floor_q = FEAT_DB_TO_Q(-60.0f);
    if (peak - noise < 24) {                    /* < 12 dB dynamic range        */
        /* all speech (tightly cut phrase) or all silence */
        return (uint8_t)(peak > FEAT_DB_TO_Q(-50.0f) ? AB_MAX(noise - 2, floor_q) : 255);
    }
    int thr = AB_MAX(noise + 24, peak - 70);    /* noise + 12 dB, peak - 35 dB  */
    thr = AB_MAX(thr, floor_q);
    return (uint8_t)AB_MIN(thr, 254);
}
/* HINT: if "No voice heard" appears although the user spoke, print noise,
 * peak and thr for the attempt: a noisy room can lift the 10th percentile
 * so that noise + 12 dB is above soft speech. Lowering 24 (12 dB) makes the
 * VAD more sensitive but also lets background noise count as speech. */

int vad_is_speech(const feat_frame_t *f, uint8_t thr) { return f->energy >= thr; }

/* speech onset needs 3 of 5 frames above threshold, to ignore clicks */
/* Looks at frames i, i+dir, ..., i+4*dir (dir = +1 forward for the start,
 * -1 backward for the end). Frames past either edge are not counted, so
 * near the edges fewer than 5 frames are available. */
static int dense(const feat_frame_t *f, uint32_t n, uint32_t i, int dir, uint8_t thr)
{
    int hits = 0;
    for (int k = 0; k < 5; k++) {
        int64_t idx = (int64_t)i + (int64_t)dir * k;
        if (idx < 0 || idx >= (int64_t)n) break;
        hits += f[idx].energy >= thr;
    }
    return hits >= 3;
}

/*
 * Find the speech region [*start, *end) of n frames.
 * Start: first frame that is above thr AND begins a dense run (3 of the next
 * 5 frames, i.e. 60 of 100 ms). End: the same, searching backwards. Then a
 * 2-frame (40 ms) margin is added on each side, so soft onsets and endings
 * (an "h", a fading vowel) are kept. Returns 0 if no speech was found.
 */
int vad_trim(const feat_frame_t *f, uint32_t n, uint8_t thr, uint32_t *start, uint32_t *end)
{
    uint32_t s = 0, e = n;
    while (s < n && !(f[s].energy >= thr && dense(f, n, s, +1, thr))) s++;
    if (s >= n) return 0;
    while (e > s && !(f[e - 1u].energy >= thr && dense(f, n, e - 1u, -1, thr))) e--;
    if (e <= s) return 0;
    s = s >= 2u ? s - 2u : 0u;                  /* 40 ms margin each side */
    e = AB_MIN(e + 2u, n);
    *start = s;
    *end = e;
    return 1;
}

/* ---------------- live phrase tracker ----------------------------------- */

/* Reset the tracker for a stream at fs samples/s. All timing tunables are in
 * 20 ms blocks. HINT: min_pause decides what counts as "end of sentence";
 * raise it (e.g. 25 = 500 ms) for slow speakers whose phrases get split,
 * lower it if several sentences come out as one phrase. margin_db is how far
 * above the noise floor counts as speech (raise it for music beds). */
void phrase_init(phrase_tracker_t *pt, uint32_t fs)
{
    memset(pt, 0, sizeof *pt);
    pt->fs = fs;
    pt->block = fs / 50u;
    pt->noise_db = -60.0f;
    pt->min_pause = 15;          /* 300 ms of quiet ends a phrase */
    pt->min_phrase = 25;         /* 500 ms minimum phrase         */
    pt->max_phrase = 600;        /* 12 s: matches FEAT_MAX_REF    */
    pt->margin_db = 12.0f;
}

/* After a seek: continue at sample `pos`, forget the partial block and the
 * current phrase. The noise floor is kept (same file, same recording). */
void phrase_set_pos(phrase_tracker_t *pt, uint64_t pos)
{
    pt->pos = pos;
    pt->acc = 0.0f;
    pt->acc_n = 0;
    pt->in_speech = 0;
    pt->run_loud = pt->run_quiet = pt->speech_blocks = 0;
}

/* Append an event if there is room; events beyond `max` are dropped. */
static int push_evt(phrase_evt_t *e, int *n, int max, uint8_t type, uint64_t pos)
{
    if (*n >= max) return 0;
    e[*n].type = type;
    e[*n].pos = pos;
    (*n)++;
    return 1;
}

/*
 * One 20 ms block of level `db` (dBFS), starting at sample block_pos.
 * State machine:
 *   not in speech: 3 loud blocks in a row (60 ms) -> START, dated 100 ms
 *                  before the first loud block;
 *   in speech:     END when there were >= min_pause quiet blocks (300 ms)
 *                  and the phrase has lasted >= min_phrase blocks (500 ms,
 *                  counting the quiet ones); END is dated 100 ms after the
 *                  quiet began, so the fading end is included.
 *                  Or forced END after max_phrase blocks (12 s); if it is
 *                  still loud, a new phrase STARTs at once.
 */
static void on_block(phrase_tracker_t *pt, float db, uint64_t block_pos,
                     phrase_evt_t *evts, int *ne, int max)
{
    /* noise floor: falls fast, rises slowly (0.05 dB per block = 2.5 dB/s) */
    /* Falling: one-pole filter, 30 % of the way to the new level per block.
     * Rising: a fixed slow creep, so speech (which is above the floor) does
     * not drag the floor up, but a louder background is learned in seconds. */
    if (db < pt->noise_db) pt->noise_db = 0.7f * pt->noise_db + 0.3f * db;
    else                   pt->noise_db += 0.05f;
    if (pt->noise_db < -90.0f) pt->noise_db = -90.0f;

    /* Speech threshold: floor + margin, but never below -55 dBFS, so in
     * digital silence the faint tail of a reverb is not "speech". */
    float thr = pt->noise_db + pt->margin_db;
    if (thr < -55.0f) thr = -55.0f;
    int loud = db > thr;

    /* Run lengths of consecutive loud / quiet blocks, and where each run
     * began (in samples). */
    if (loud) {
        if (pt->run_loud == 0) pt->loud_start = block_pos;
        pt->run_loud++;
        pt->run_quiet = 0;
    } else {
        if (pt->run_quiet == 0) pt->quiet_start = block_pos;
        pt->run_quiet++;
        pt->run_loud = 0;
    }

    if (!pt->in_speech) {
        if (pt->run_loud >= 3u) {                      /* 60 ms of sound: phrase starts */
            pt->in_speech = 1;
            pt->speech_blocks = pt->run_loud;
            /* start 100 ms early so the first consonant is not cut */
            uint64_t back = (uint64_t)pt->block * 5u;
            pt->phrase_start = pt->loud_start > back ? pt->loud_start - back : 0u;
            push_evt(evts, ne, max, PHRASE_EVT_START, pt->phrase_start);
        }
        return;
    }

    pt->speech_blocks++;                               /* phrase length so far, quiet included */
    int long_pause = pt->run_quiet >= pt->min_pause && pt->speech_blocks >= pt->min_phrase;
    int too_long   = pt->speech_blocks >= pt->max_phrase;
    if (long_pause || too_long) {
        uint64_t end = long_pause ? pt->quiet_start + (uint64_t)pt->block * 5u : block_pos;
        push_evt(evts, ne, max, PHRASE_EVT_END, end);
        pt->in_speech = 0;
        pt->speech_blocks = 0;
        if (too_long && loud) {                        /* speech continues: new phrase */
            pt->in_speech = 1;
            pt->phrase_start = block_pos;
            push_evt(evts, ne, max, PHRASE_EVT_START, block_pos);
        }
    }
}

/*
 * Feed n mono samples (any block size, any rate given to phrase_init).
 * Every `block` samples (20 ms) the mean-square level is turned into dBFS
 * and passed to on_block(). Event positions are absolute sample indices
 * (pt->pos counts all samples fed since the last phrase_set_pos); the
 * caller converts them to ms. Returns the number of events written (<= max).
 */
int phrase_feed(phrase_tracker_t *pt, const int16_t *x, uint32_t n,
                phrase_evt_t *evts, int max_evts)
{
    int ne = 0;
    for (uint32_t i = 0; i < n; i++) {
        float v = (float)x[i] * (1.0f / 32768.0f);
        pt->acc += v * v;
        if (++pt->acc_n == pt->block) {
            /* block_pos = sample index of the block's FIRST sample (the
             * block may have begun in the previous call). */
            float db = 10.0f * log10f(pt->acc / (float)pt->block + 1e-10f);
            on_block(pt, db, pt->pos + i + 1u - pt->block, evts, &ne, max_evts);
            pt->acc = 0.0f;
            pt->acc_n = 0;
        }
    }
    pt->pos += n;
    return ne;
}
