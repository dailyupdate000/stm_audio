/*
 * vad.h -- voice activity detection.
 * vad.h —— 语音活动检测（voice activity detection，VAD）。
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
 *
 * 1) 离线，在特征帧上（练习比对）：用 vad_threshold 求阈值，vad_trim 得到语音区间 [start, end)。
 * 2) 对正在播放的音频（任意采样率）做实时短句跟踪。找出句子之间的停顿，
 *    使用户可以逐句跳转，并练习"刚刚听到的那一句"：见上面的 phrase_init / phrase_feed。
 */
#ifndef VAD_H
#define VAD_H

#include "platform.h"
#include "features.h"

uint8_t vad_threshold(const feat_frame_t *f, uint32_t n);
int     vad_is_speech(const feat_frame_t *f, uint8_t thr);
/* Returns 1 and the speech region if speech was found, else 0.
 * 找到语音时返回 1 并给出语音区间，否则返回 0。 */
int     vad_trim(const feat_frame_t *f, uint32_t n, uint8_t thr, uint32_t *start, uint32_t *end);

/* ---- live phrase tracker ---- */
/* 实时短句跟踪器 */
enum { PHRASE_EVT_START = 1, PHRASE_EVT_END = 2 };

typedef struct {
    uint8_t  type;
    uint64_t pos;                   /* source frame index / 源帧序号 */
} phrase_evt_t;

typedef struct {
    uint32_t fs, block;             /* block = 20 ms in samples / block = 20 ms 对应的样本数 */
    float    acc;
    uint32_t acc_n;
    uint64_t pos;                   /* frames consumed so far / 迄今已消耗的帧数 */
    float    noise_db;
    int      in_speech;
    uint32_t run_loud, run_quiet, speech_blocks;
    uint64_t loud_start, quiet_start, phrase_start;
    /* tunables (blocks of 20 ms) / 可调参数（以 20 ms 块为单位） */
    uint32_t min_pause, min_phrase, max_phrase;
    float    margin_db;             /* speech = noise floor + margin / 语音 = 噪声底 + 余量 */
} phrase_tracker_t;

void phrase_init(phrase_tracker_t *pt, uint32_t fs);
void phrase_set_pos(phrase_tracker_t *pt, uint64_t pos);   /* after a seek / 跳转（seek）之后调用 */
int  phrase_feed(phrase_tracker_t *pt, const int16_t *mono, uint32_t n,
                 phrase_evt_t *evts, int max_evts);

#endif
