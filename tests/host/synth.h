/*
 * synth.h -- tiny "speech-like" signal generator for offline tests.
 * Each syllable is a glottal pulse train (pitch f0) through three formant
 * resonators (the vowel), optionally preceded by a noise burst (consonant).
 * Different f0 = different speaker; stretch = different speaking speed.
 */
#ifndef SYNTH_H
#define SYNTH_H

#include <stdint.h>

typedef struct { char vowel; char consonant; /* 0 or 's','t','k' */ float dur_s; } syl_t;

/* Renders syllables (with 'pause' seconds of silence between them, and
 * lead/tail silence) at 16 kHz into out. Returns samples written. */
uint32_t synth_render(const syl_t *syl, int n, float f0, float stretch, float pause_s,
                      float lead_s, float noise_db, int16_t *out, uint32_t cap, uint32_t seed);
/* Sentence melody for the following synth_render() calls: st[k] is the
 * pitch of syllable k in semitones above f0 (n values; missing ones = 0).
 * Pass NULL for a flat melody (the default). Examples used by the tests:
 *   question  {0,0,0,0,0,1,4,8}    rise on the last syllables
 *   statement {3,3,2,2,1,0,-2,-4}  gentle fall */
void synth_set_melody(const float *st, int n);
/* Start time (s) of syllable k in a render with the same parameters. */
float synth_syl_start(const syl_t *syl, int k, float stretch, float pause_s, float lead_s);

#endif
