/*
 * features.h -- streaming log-mel feature extractor for speech comparison.
 *
 * Input : mono int16 at 16 kHz (FEAT_FS)
 * Frame : 25 ms Hamming window, 20 ms hop, 512-point FFT
 * Output: per frame
 *           - 20 mel bands (100..7600 Hz) and the frame energy, each one byte
 *             in 0.5 dB steps: q = (dB + 100) * 2, so 0 = -100 dBFS;
 *           - the voice pitch (fundamental frequency F0) as one byte in
 *             quarter-semitone steps above 50 Hz, 0 = unvoiced (FEAT_PITCH_*).
 *         22 bytes per 20 ms -> 12 s phrase = 13.2 KB.
 *
 * Two kinds of information, used for two different questions:
 *
 *   WHAT was said  -> log-mel bands. They describe the spectral envelope
 *                     (vowel formants, hiss of "s", burst of "t") and are
 *                     fairly independent of the speaker's pitch, so a
 *                     learner's voice can be compared with a native
 *                     speaker's recording (practice/compare.c, words).
 *   HOW it was said -> pitch. The melody of the sentence: a question rises
 *                     at the end, a statement falls, Chinese/Vietnamese use
 *                     pitch to tell words apart (compare.c, intonation).
 *
 * Pitch estimation: YIN (de Cheveigne & Kawahara, JASA 2002), see feat_frame()
 * and docs/algorithms.md section 4.10.
 */
#ifndef FEATURES_H
#define FEATURES_H

#include "platform.h"

#define FEAT_FS             16000u
#define FEAT_WIN            400u
#define FEAT_HOP            320u
#define FEAT_FFT            512u
#define FEAT_BANDS          20u
#define FEAT_MS_PER_FRAME   20u
#define FEAT_MAX_REF        600u        /* 12 s reference phrase */
#define FEAT_MAX_USER       850u        /* 17 s user attempt     */

/* Pitch range searched by YIN: 70..400 Hz covers men, women and most
 * children's speaking voices. One step = 1/4 semitone (3 % in frequency). */
#define FEAT_PITCH_MIN_HZ   70.0f
#define FEAT_PITCH_MAX_HZ   400.0f
#define FEAT_PITCH_REF_HZ   50.0f       /* value 1 would be 50 Hz         */
#define FEAT_PITCH_STEPS    4.0f        /* steps per semitone             */
#define FEAT_PITCH_NONE     0u          /* unvoiced / silence             */

#define FEAT_DB_TO_Q(db)    ((int)(((db) + 100.0f) * 2.0f + 0.5f))
#define FEAT_Q_TO_DB(q)     ((float)(q) * 0.5f - 100.0f)

typedef struct {
    uint8_t band[FEAT_BANDS];           /* log-mel, 0.5 dB steps                 */
    uint8_t energy;                     /* frame energy, 0.5 dB steps            */
    uint8_t pitch;                      /* F0, see feat_pitch_hz(); 0 = unvoiced */
} feat_frame_t;

typedef struct {
    feat_frame_t *frames;
    uint32_t cap, count;
    int16_t  pend[FEAT_WIN];
    uint32_t pend_len;
    uint32_t dropped;                   /* frames lost because cap was reached */
} feat_stream_t;

void feat_global_init(void);            /* tables; call once at boot */
void feat_init(feat_stream_t *fs, feat_frame_t *storage, uint32_t cap);
void feat_push(feat_stream_t *fs, const int16_t *mono16k, uint32_t n);
/* Compute one frame from FEAT_WIN samples (used by feat_push and tests). */
void feat_frame(const int16_t *win400, feat_frame_t *out);

/* Pitch byte <-> frequency / semitones. Semitones are what the ear hears:
 * the same melody sung by a man (100 Hz) and a woman (200 Hz) differs by a
 * constant 12 semitones, so melodies are compared in semitones. */
float   feat_pitch_hz(uint8_t q);              /* 0 for FEAT_PITCH_NONE */
float   feat_pitch_semitones(uint8_t q);       /* semitones above 50 Hz */
uint8_t feat_pitch_quantise(float hz);         /* 0 if hz <= 0           */

#endif
