/*
 * recorder.h -- record the microphone (wired headset, on-board mic or the
 * Bluetooth headset via HFP) to a WAV file and/or a feature stream.
 *
 * Auto-stop (practice): stops after `silence_ms` of quiet that follows
 * at least 300 ms of speech, or at max_ms. Free recording: auto_stop = 0.
 */
#ifndef RECORDER_H
#define RECORDER_H

#include <stdint.h>
#include "features.h"

typedef enum { REC_IDLE = 0, REC_WAITING, REC_SPEECH, REC_DONE } rec_state_t;

/* 0 ok; -1 = the WAV file could not be created (the recording still runs,
 * without a file: level, auto-stop and features keep working). */
int         rec_start(const char *wav_path_or_null, feat_stream_t *fs,
                      uint32_t max_ms, uint32_t silence_ms, int auto_stop);
void        rec_process(void);
void        rec_stop(void);
rec_state_t rec_state(void);
int         rec_active(void);
uint32_t    rec_ms(void);
int         rec_level_db(void);          /* last 20 ms, dBFS (-90..0) for the level meter */
const char *rec_path(void);

#endif
