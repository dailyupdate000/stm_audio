/*
 * timestretch.h -- change playback speed WITHOUT changing pitch (WSOLA).
 * timestretch.h —— 改变播放速度而不改变音高（变速不变调，WSOLA）。
 *
 * Waveform-Similarity Overlap-Add: the output is built from 20 ms Hann
 * windowed grains with 50 % overlap. For each grain the input read position
 * advances by speed * hop; the exact grain start is searched in +-5 ms for the
 * best waveform match with the natural continuation of the previous grain,
 * so periodic signals (voice, notes) join without phase jumps.
 * 波形相似叠加（Waveform-Similarity Overlap-Add）：输出由 20 ms、加 Hann 窗、
 * 50 % 重叠的颗粒（grain）拼成。每个颗粒的输入读取位置前进 speed * hop；在 +-5 ms
 * 范围内搜索颗粒的精确起点，使其波形与上一颗粒的自然延续最匹配，
 * 因此周期性信号（人声、音符）拼接时没有相位跳变。
 *
 * Streaming use:
 *     ts_init(&ts, 44100, 2);
 *     ts_set_speed(&ts, 1.25f);                 // any time, even while playing
 *     while (...) {
 *         n = ts_push(&ts, pcm, frames);        // returns frames accepted
 *         m = ts_pull(&ts, out, out_cap);       // returns frames produced
 *     }
 * 流式用法（见上方示例）：ts_set_speed 可随时调用，播放中也可以；ts_push 返回被接收的
 * 帧数；ts_pull 返回产生的帧数。
 * At speed 1.00 the output equals the input exactly and is not delayed; only
 * the first hop (10 ms) after ts_init/ts_reset is faded in by the window.
 * CPU: about 6 MIPS at 44.1 kHz stereo on Cortex-M4F. RAM: sizeof(ts_t) ~ 26 KB.
 * (The CPU figure is an estimate from the operation count, not yet measured
 * on hardware.)
 * 速度为 1.00 时输出与输入完全相同且没有延迟；只有 ts_init/ts_reset 之后的第一个
 * hop（10 ms）会被窗函数淡入。
 * CPU：在 Cortex-M4F 上处理 44.1 kHz 立体声约 6 MIPS。RAM：sizeof(ts_t) ~ 26 KB。
 * （CPU 数字是根据运算次数估算的，尚未在硬件上实测。）
 */
#ifndef TIMESTRETCH_H
#define TIMESTRETCH_H

#include "platform.h"

#define TS_SPEED_MIN    0.50f
#define TS_SPEED_MAX    2.00f
#define TS_MAX_FS       48000u
#define TS_MAX_CH       2u
#define TS_MAX_N        ((TS_MAX_FS / 50u) & ~1u)        /* 20 ms grain / 20 ms 颗粒 */
#define TS_MAX_HOP      (TS_MAX_N / 2u)
#define TS_BUF_FRAMES   4096u                            /* power of two / 2 的幂 */

typedef struct {
    uint32_t fs, ch;
    uint32_t N, hop, search;        /* grain, output hop, search radius (frames) / 颗粒长度、输出 hop、搜索半径（帧） */
    float    speed;

    int16_t  buf[TS_BUF_FRAMES * TS_MAX_CH];   /* input ring, absolute frame index / 输入环形缓冲区，按绝对帧序号索引 */
    uint64_t buf_start;             /* absolute index of oldest frame kept / 保留的最旧帧的绝对序号 */
    uint64_t buf_end;               /* absolute index one past newest frame / 最新帧之后一帧的绝对序号 */

    double   ideal_pos;             /* ideal input position of next grain / 下一颗粒的理想输入位置 */
    uint64_t prev_pos;              /* chosen start of previous grain / 上一颗粒选定的起点 */
    int      have_prev;

    float    win[TS_MAX_N];
    float    overlap[TS_MAX_HOP * TS_MAX_CH];  /* windowed tail of previous grain / 上一颗粒加窗后的尾部 */
    int16_t  out[TS_MAX_HOP * TS_MAX_CH];
    uint32_t out_len, out_rd;       /* frames in out[], frames already pulled / out[] 中的帧数、已取走的帧数 */
    int      flushing;
    uint64_t frames_out;            /* statistics / 统计 */
} ts_t;

void     ts_init(ts_t *ts, uint32_t fs, uint32_t channels);
void     ts_reset(ts_t *ts);                     /* drop everything (after seek) / 丢弃全部数据（跳转后） */
void     ts_set_speed(ts_t *ts, float speed);    /* clamped to [0.5, 2.0] / 限制在 [0.5, 2.0] */
float    ts_get_speed(const ts_t *ts);
uint32_t ts_space(const ts_t *ts);               /* frames ts_push will accept / ts_push 能接收的帧数 */
uint32_t ts_push(ts_t *ts, const int16_t *in, uint32_t frames);
uint32_t ts_pull(ts_t *ts, int16_t *out, uint32_t max_frames);
void     ts_flush(ts_t *ts);                     /* end of input: pad with zeros / 输入结束：用零填充 */
/* Input position (frames since reset) of the audio being output right now.
 * Use it for the progress bar: it advances at speed x real time.
 * 当前正在输出的音频对应的输入位置（自复位以来的帧数）。
 * 用于进度条：它以 speed 倍实时速度前进。 */
uint64_t ts_source_pos(const ts_t *ts);

#endif
