/*
 * resampler.h -- streaming sample-rate converter (any ratio), int16 interleaved.
 * resampler.h —— 流式采样率转换器（任意比例），int16 交织格式。
 *
 * 4-point cubic Hermite interpolation. When downsampling, a 4th-order
 * Butterworth low-pass (two biquads) at 0.45 * out_fs runs first to limit
 * aliasing. Good enough for speech and for feeding a headset; for
 * hi-fi 44.1 <-> 48 kHz conversion choose a matching I2S rate instead (the
 * audio engine does that automatically when the codec supports the rate).
 * 采用 4 点三次 Hermite 插值。降采样时先经过一个截止频率为 0.45 * out_fs 的
 * 4 阶 Butterworth 低通滤波器（两个 biquad 双二阶节）以抑制混叠。对语音和
 * 向耳机送音已足够好；若要做高保真的 44.1 <-> 48 kHz 转换，应改为选用匹配的
 * I2S 采样率（当编解码器支持该采样率时，音频引擎会自动这样做）。
 *
 *     rs_init(&rs, 48000, 16000, 2);
 *     produced = rs_process(&rs, in, in_frames, out, out_cap, &used);
 */
#ifndef RESAMPLER_H
#define RESAMPLER_H

#include "platform.h"

#define RS_MAX_CH 2u

typedef struct { float b0, b1, b2, a1, a2, z1, z2; } rs_biquad_t;

typedef struct {
    uint32_t in_fs, out_fs, ch;
    double   step;                       /* input frames per output frame / 每个输出帧对应的输入帧数 */
    double   frac;                       /* position between hist[1] and hist[2] / 在 hist[1] 与 hist[2] 之间的位置 */
    float    hist[RS_MAX_CH][4];         /* x[-1], x[0], x[1], x[2] */
    int      primed;                     /* history frames received (0..3) / 已收到的历史帧数（0..3） */
    int      use_lpf;
    rs_biquad_t lpf[RS_MAX_CH][2];
} resampler_t;

void     rs_init(resampler_t *rs, uint32_t in_fs, uint32_t out_fs, uint32_t channels);
void     rs_reset(resampler_t *rs);
int      rs_is_bypass(const resampler_t *rs);
/* Converts up to in_frames input frames. Stops when out_cap is reached.
 * *in_used = input frames consumed. Returns output frames written.
 * 最多转换 in_frames 个输入帧，达到 out_cap 时停止。
 * *in_used = 已消耗的输入帧数。返回写入的输出帧数。 */
uint32_t rs_process(resampler_t *rs, const int16_t *in, uint32_t in_frames,
                    int16_t *out, uint32_t out_cap, uint32_t *in_used);
/* Mono helper: mixes interleaved stereo to mono (average).
 * 单声道辅助函数：把交织立体声混合为单声道（取平均）。 */
void     rs_mix_mono(const int16_t *in, uint32_t frames, uint32_t ch, int16_t *out);

#endif
