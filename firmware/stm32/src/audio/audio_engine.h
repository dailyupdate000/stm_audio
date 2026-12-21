/*
 * audio_engine.h -- the playback / capture pipeline.
 *
 *   file -> decoder (WAV/MP3) -> resampler -> time-stretch (speed) -> gain/fade
 *        -> output FIFO -> DMA ISR -> I2S2 (wired codec) or I2S3 (Bluetooth module)
 *   mic  <- I2S RX ISR (codec ADC or headset mic over HFP) -> mic FIFO -> recorder
 *
 * Everything heavy runs in engine_process() from the main loop; the DMA
 * interrupts only copy between FIFOs and DMA buffers.
 *
 * Engine rate and I2S rate (both I2S ports share one clock):
 *                         engine      I2S
 *   wired, music          file rate   same (8/16/22.05/32/44.1/48 kHz, else 44.1)
 *   wired, practice       16000       16000
 *   Bluetooth, music      48000       48000 (module FSC-BT1036C: fixed 48 kHz I2S)
 *   Bluetooth, practice   16000       48000 -- converted x3 in the DMA interrupts
 *                                        (rate3.h), both directions
 * The module itself turns the 48 kHz stream into SBC (A2DP) or into
 * 8/16 kHz voice (HFP), and the headset microphone back into 48 kHz.
 */
#ifndef AUDIO_ENGINE_H
#define AUDIO_ENGINE_H

#include <stdint.h>
#include "features.h"

typedef enum { ROUTE_WIRED = 0, ROUTE_BT = 1 } out_route_t;
typedef enum { ENG_STOPPED = 0, ENG_PLAYING, ENG_PAUSED, ENG_ENDED } eng_state_t;
typedef enum { PH_NONE = 0, PH_START, PH_END } phrase_ev_t;

void        engine_init(void);
int         engine_open(const char *path);          /* 0 ok; keeps state STOPPED */
void        engine_close(void);
const char *engine_path(void);
void        engine_play(void);
void        engine_pause(void);                      /* 10 ms fade, no click */
void        engine_toggle(void);
void        engine_stop(void);                       /* pause + rewind */
void        engine_seek_ms(uint32_t ms);
void        engine_seek_rel(int32_t delta_ms);
eng_state_t engine_state(void);
uint32_t    engine_pos_ms(void);
uint32_t    engine_duration_ms(void);

void        engine_set_speed(float speed);           /* 0.5..2.0, live */
float       engine_speed(void);
void        engine_set_volume(uint32_t pct);         /* 0..100 */
uint32_t    engine_volume(void);
void        engine_set_route(out_route_t r, int bt_hfp);
out_route_t engine_route(void);
void        engine_set_voice_mode(int on);           /* force 16 kHz (practice, recording) */
uint32_t    engine_out_rate(void);

/* A-B repeat. a >= b clears. */
void        engine_set_loop(uint32_t a_ms, uint32_t b_ms);
void        engine_clear_loop(void);
int         engine_loop(uint32_t *a_ms, uint32_t *b_ms);
/* Pause automatically when the position reaches ms (0 = off). */
void        engine_stop_at(uint32_t ms);

/* Phrases (sentences) found while playing: see practice/vad.h */
int         engine_phrase_start_before(uint32_t ms, uint32_t *start_ms);   /* 1 if known */
int         engine_phrase_start_after(uint32_t ms, uint32_t *start_ms);
phrase_ev_t engine_phrase_event(uint32_t *ms);       /* pops the last live event */

/* Reference feature tap: features of what is being played (voice mode only). */
void        engine_set_ref_tap(feat_stream_t *fs);

/* Microphone: mono samples at engine_out_rate(). */
void        engine_mic_enable(int on);
uint32_t    engine_mic_read(int16_t *dst, uint32_t max);
uint32_t    engine_mic_overruns(void);

/* Lend the time-stretch input buffer (16 KB) as scratch memory, e.g. to the
 * DTW of the practice comparison. Playback is paused; the pipeline is flushed
 * automatically before audio runs again. */
void       *engine_scratch(uint32_t *bytes);

void        engine_beep(uint16_t hz, uint16_t ms);   /* UI sound, mixed into the output */
void        engine_process(void);                    /* call often from the main loop */
uint32_t    engine_underruns(void);

#endif
