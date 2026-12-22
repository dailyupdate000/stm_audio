/*
 * audio_engine.h -- the playback / capture pipeline.
 * audio_engine.h —— 播放 / 采集流水线。
 *
 *   file -> decoder (WAV/MP3) -> resampler -> time-stretch (speed) -> gain/fade
 *        -> output FIFO -> DMA ISR -> I2S2 (wired codec) or I2S3 (Bluetooth module)
 *   mic  <- I2S RX ISR (codec ADC or headset mic over HFP) -> mic FIFO -> recorder
 *
 * 流程：文件 -> 解码器（WAV/MP3）-> 重采样器 -> 变速不变调（time-stretch，速度）-> 增益/淡入淡出
 * -> 输出 FIFO -> DMA 中断服务程序（ISR）-> I2S2（有线 codec）或 I2S3（蓝牙模块）；
 * 麦克风 <- I2S RX 中断（codec ADC 或经 HFP 的耳机麦克风）-> 麦克风 FIFO -> 录音器。
 *
 * Everything heavy runs in engine_process() from the main loop; the DMA
 * interrupts only copy between FIFOs and DMA buffers.
 * 所有耗时的处理都在主循环调用的 engine_process() 中进行；DMA 中断只在
 * FIFO 与 DMA 缓冲区之间拷贝数据。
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
 *
 * 引擎采样率与 I2S 采样率（两个 I2S 端口共用一个时钟）：上表中，有线音乐模式下
 * 引擎采样率等于文件采样率，I2S 相同（8/16/22.05/32/44.1/48 kHz，否则用 44.1）；
 * 有线练习模式均为 16000；蓝牙音乐模式均为 48000（模块 FSC-BT1036C 的 I2S 固定为
 * 48 kHz）；蓝牙练习模式引擎为 16000、I2S 为 48000，在 DMA 中断中做 x3 转换
 * （rate3.h），收发两个方向都如此。
 * 模块自身把 48 kHz 数据流转换成 SBC（A2DP）或 8/16 kHz 语音（HFP），并把耳机
 * 麦克风的信号转换回 48 kHz。
 */
#ifndef AUDIO_ENGINE_H
#define AUDIO_ENGINE_H

#include <stdint.h>
#include "features.h"

typedef enum { ROUTE_WIRED = 0, ROUTE_BT = 1 } out_route_t;
typedef enum { ENG_STOPPED = 0, ENG_PLAYING, ENG_PAUSED, ENG_ENDED } eng_state_t;
typedef enum { PH_NONE = 0, PH_START, PH_END } phrase_ev_t;

void        engine_init(void);
int         engine_open(const char *path);          /* 0 ok; keeps state STOPPED / 返回 0 表示成功；状态保持 STOPPED */
void        engine_close(void);
const char *engine_path(void);
void        engine_play(void);
void        engine_pause(void);                      /* 10 ms fade, no click / 10 ms 淡出，无爆音 */
void        engine_toggle(void);
void        engine_stop(void);                       /* pause + rewind / 暂停并回到开头 */
void        engine_seek_ms(uint32_t ms);
void        engine_seek_rel(int32_t delta_ms);
eng_state_t engine_state(void);
uint32_t    engine_pos_ms(void);
uint32_t    engine_duration_ms(void);

void        engine_set_speed(float speed);           /* 0.5..2.0, live / 0.5..2.0，可实时调整 */
float       engine_speed(void);
void        engine_set_volume(uint32_t pct);         /* 0..100 */
uint32_t    engine_volume(void);
void        engine_set_route(out_route_t r, int bt_hfp);
out_route_t engine_route(void);
void        engine_set_voice_mode(int on);           /* force 16 kHz (practice, recording) / 强制 16 kHz（练习、录音） */
uint32_t    engine_out_rate(void);

/* A-B repeat. a >= b clears.
 * A-B 复读。a >= b 时清除。 */
void        engine_set_loop(uint32_t a_ms, uint32_t b_ms);
void        engine_clear_loop(void);
int         engine_loop(uint32_t *a_ms, uint32_t *b_ms);
/* Pause automatically when the position reaches ms (0 = off).
 * 播放位置到达 ms 时自动暂停（0 = 关闭）。 */
void        engine_stop_at(uint32_t ms);

/* Phrases (sentences) found while playing: see practice/vad.h
 * 播放时检测到的短语（句子）：见 practice/vad.h */
int         engine_phrase_start_before(uint32_t ms, uint32_t *start_ms);   /* 1 if known / 已知时返回 1 */
int         engine_phrase_start_after(uint32_t ms, uint32_t *start_ms);
phrase_ev_t engine_phrase_event(uint32_t *ms);       /* pops the last live event / 取出最近一个实时事件 */

/* Reference feature tap: features of what is being played (voice mode only).
 * 参考特征抽头：正在播放内容的特征（仅语音模式）。 */
void        engine_set_ref_tap(feat_stream_t *fs);

/* Microphone: mono samples at engine_out_rate().
 * 麦克风：采样率为 engine_out_rate() 的单声道样本。 */
void        engine_mic_enable(int on);
uint32_t    engine_mic_read(int16_t *dst, uint32_t max);
uint32_t    engine_mic_overruns(void);

/* Lend the time-stretch input buffer (16 KB) as scratch memory, e.g. to the
 * DTW of the practice comparison. Playback is paused; the pipeline is flushed
 * automatically before audio runs again.
 * 把变速不变调（time-stretch）的输入缓冲区（16 KB）借出作为临时内存，例如供
 * 练习比对中的 DTW 使用。此时播放处于暂停状态；音频再次运行前流水线会自动清空。 */
void       *engine_scratch(uint32_t *bytes);

void        engine_beep(uint16_t hz, uint16_t ms);   /* UI sound, mixed into the output / 界面提示音，混入输出 */
void        engine_process(void);                    /* call often from the main loop / 在主循环中频繁调用 */
uint32_t    engine_underruns(void);

#endif
