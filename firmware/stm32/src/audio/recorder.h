/*
 * recorder.h -- record the microphone (wired headset, on-board mic or the
 * Bluetooth headset via HFP) to a WAV file and/or a feature stream.
 * recorder.h —— 把麦克风（有线耳机、板载麦克风或通过 HFP 连接的蓝牙耳机）
 * 录制到 WAV 文件和/或特征流。
 *
 * Auto-stop (practice): stops after `silence_ms` of quiet that follows
 * at least 300 ms of speech, or at max_ms. Free recording: auto_stop = 0.
 * 自动停止（练习）：在至少 300 ms 的语音之后出现 `silence_ms` 的静音时停止，
 * 或到达 max_ms 时停止。自由录音：auto_stop = 0。
 */
#ifndef RECORDER_H
#define RECORDER_H

#include <stdint.h>
#include "features.h"

typedef enum { REC_IDLE = 0, REC_WAITING, REC_SPEECH, REC_DONE } rec_state_t;

/* 0 ok; -1 = the WAV file could not be created (the recording still runs,
 * without a file: level, auto-stop and features keep working).
 * 0 表示成功；-1 表示无法创建 WAV 文件（录音仍会进行，只是没有文件：电平、
 * 自动停止和特征提取照常工作）。 */
int         rec_start(const char *wav_path_or_null, feat_stream_t *fs,
                      uint32_t max_ms, uint32_t silence_ms, int auto_stop);
void        rec_process(void);
void        rec_stop(void);
rec_state_t rec_state(void);
int         rec_active(void);
uint32_t    rec_ms(void);
int         rec_level_db(void);          /* last 20 ms, dBFS (-90..0) for the level meter / 最近 20 ms 的电平，dBFS（-90..0），供电平表使用 */
const char *rec_path(void);

#endif
