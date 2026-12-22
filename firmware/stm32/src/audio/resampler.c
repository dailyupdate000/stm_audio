/* resampler.c -- see resampler.h */
/* resampler.c —— 见 resampler.h */
/*
 * Streaming sample-rate converter between the file rate and the engine rate,
 * called from fill_stage() in audio_engine.c (main loop only, no ISR use).
 * 在文件采样率与引擎采样率之间进行转换的流式采样率转换器，
 * 由 audio_engine.c 中的 fill_stage() 调用（仅限主循环，不在 ISR 中使用）。
 *
 * Method (docs/algorithms.md section 2):
 *   1. If out_fs < in_fs: 4th-order Butterworth low-pass at 0.45 * out_fs,
 *      built as two cascaded biquads, run at the INPUT rate (anti-aliasing).
 *   2. 4-point cubic Hermite (Catmull-Rom) interpolation at fractional input
 *      positions that advance by step = in_fs / out_fs per output frame.
 *   in_fs == out_fs: plain copy (bit exact), the common wired-music case.
 * 方法（docs/algorithms.md 第 2 节）：
 *   1. 若 out_fs < in_fs：使用截止频率为 0.45 * out_fs 的 4 阶 Butterworth
 *      低通滤波器，由两个级联的双二阶节（biquad）构成，以输入采样率运行（抗混叠）。
 *   2. 在小数输入位置上做 4 点三次 Hermite（Catmull-Rom）插值，
 *      每输出一帧，位置前进 step = in_fs / out_fs。
 *   in_fs == out_fs：直接复制（逐位一致），这是有线播放音乐的常见情况。
 *
 * State per channel: hist[c][0..3] = the last four (filtered) input frames
 * x[-1], x[0], x[1], x[2]; frac (0 <= frac < 1 when emitting) is the output
 * position between hist[1] and hist[2]. Units: frames throughout.
 * 每个声道的状态：hist[c][0..3] = 最近四个（经滤波的）输入帧
 * x[-1]、x[0]、x[1]、x[2]；frac（输出时 0 <= frac < 1）是位于 hist[1] 与
 * hist[2] 之间的输出位置。单位全部为帧。
 *
 * Quality: the 12 kHz -> 4 kHz fold test (48 -> 16 kHz) leaves about -25 dB.
 * Enough for speech features (mel bands stop at 7.6 kHz) and headsets; for
 * music the engine avoids resampling by choosing a matching I2S rate.
 * 质量：12 kHz -> 4 kHz 折叠测试（48 -> 16 kHz）残留约 -25 dB。
 * 对语音特征（mel 频带止于 7.6 kHz）和耳机来说已足够；对于音乐，
 * 引擎会选择匹配的 I2S 采样率来避免重采样。
 *
 * HINT: if downsampled speech sounds dull, the 0.45 factor (cut-off relative
 *       to out_fs) can move towards 0.48 at the cost of more aliasing; if it
 *       sounds "zingy", lower it. Test with the 12 kHz tone case in tests/host.
 * 提示：如果降采样后的语音听起来发闷，可以把 0.45 系数（相对于 out_fs 的截止频率）
 *       调向 0.48，代价是混叠增加；如果听起来“刺耳”，则调低它。
 *       用 tests/host 中的 12 kHz 单音用例进行测试。
 * HINT: when upsampling (e.g. 44.1 -> 48 kHz for Bluetooth) there is no
 *       filter at all; Hermite's own smoothing is the only image rejection.
 * 提示：升采样时（例如蓝牙的 44.1 -> 48 kHz）完全没有滤波器；
 *       Hermite 插值本身的平滑是唯一的镜像抑制手段。
 */
#include "resampler.h"
#include <math.h>
#include <string.h>

/*
 * RBJ "audio EQ cookbook" low-pass biquad, coefficients normalised by a0.
 * Two of these with Q = 0.5412 and Q = 1.3066 (the pole-pair Qs of a 4th-order
 * Butterworth, 1 / (2 cos(pi/8)) and 1 / (2 cos(3pi/8))) give a maximally
 * flat 4th-order response with -3 dB at fc.
 * RBJ "audio EQ cookbook" 低通双二阶滤波器，系数已按 a0 归一化。
 * 两个这样的滤波器分别取 Q = 0.5412 和 Q = 1.3066（4 阶 Butterworth 两对极点的 Q 值，
 * 即 1 / (2 cos(pi/8)) 和 1 / (2 cos(3pi/8))），得到在 fc 处为 -3 dB 的
 * 最大平坦 4 阶响应。
 */
static void biquad_lowpass(rs_biquad_t *q, float fc, float fs, float Q)
{
    float w0 = 2.0f * 3.14159265f * fc / fs;
    float alpha = sinf(w0) / (2.0f * Q), cw = cosf(w0);
    float a0 = 1.0f + alpha;
    q->b0 = (1.0f - cw) * 0.5f / a0;
    q->b1 = (1.0f - cw) / a0;
    q->b2 = q->b0;
    q->a1 = -2.0f * cw / a0;
    q->a2 = (1.0f - alpha) / a0;
    q->z1 = q->z2 = 0.0f;
}

/* One sample through the biquad. Transposed direct form II needs only two
 * state values and behaves well in float.
 * 让一个样本通过双二阶滤波器。转置直接 II 型只需要两个状态值，
 * 且在浮点运算下表现良好。 */
static inline float biquad_run(rs_biquad_t *q, float x)      /* transposed DF-II / 转置直接 II 型 */
{
    float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

/* Set up in_fs -> out_fs (Hz) for 1..RS_MAX_CH channels; clears all state.
 * The first output appears after 3 input frames (history priming).
 * 为 1..RS_MAX_CH 个声道设置 in_fs -> out_fs（Hz）的转换；清除所有状态。
 * 第一个输出在 3 个输入帧之后出现（历史缓冲预填充）。 */
void rs_init(resampler_t *rs, uint32_t in_fs, uint32_t out_fs, uint32_t channels)
{
    memset(rs, 0, sizeof *rs);
    rs->in_fs = in_fs;
    rs->out_fs = out_fs;
    rs->ch = channels > RS_MAX_CH ? RS_MAX_CH : (channels ? channels : 1u);
    /* input frames advanced per output frame: > 1 when downsampling */
    /* 每个输出帧前进的输入帧数：降采样时 > 1 */
    rs->step = (double)in_fs / (double)out_fs;
    rs->use_lpf = out_fs < in_fs;
    if (rs->use_lpf) {
        for (uint32_t c = 0; c < rs->ch; c++) {             /* Butterworth Q values / Butterworth 的 Q 值 */
            biquad_lowpass(&rs->lpf[c][0], 0.45f * (float)out_fs, (float)in_fs, 0.5412f);
            biquad_lowpass(&rs->lpf[c][1], 0.45f * (float)out_fs, (float)in_fs, 1.3066f);
        }
    }
}

void rs_reset(resampler_t *rs)
{
    rs_init(rs, rs->in_fs, rs->out_fs, rs->ch);
}

int rs_is_bypass(const resampler_t *rs) { return rs->in_fs == rs->out_fs; }

/* Catmull-Rom / cubic Hermite between y1 and y2, t in [0,1) */
/* 在 y1 与 y2 之间做 Catmull-Rom / 三次 Hermite 插值，t 属于 [0,1) */
/*
 * y[0..3] = x[-1], x[0], x[1], x[2]. The slopes at x[0] and x[1] are the
 * central differences (x[1] - x[-1]) / 2 and (x[2] - x[0]) / 2; c0..c3 are
 * the polynomial coefficients, evaluated with Horner's rule. Passes exactly
 * through x[0] at t = 0 and x[1] at t = 1.
 * y[0..3] = x[-1]、x[0]、x[1]、x[2]。x[0] 和 x[1] 处的斜率取中心差分
 * (x[1] - x[-1]) / 2 和 (x[2] - x[0]) / 2；c0..c3 是多项式系数，
 * 用 Horner 法则求值。曲线在 t = 0 时精确经过 x[0]，在 t = 1 时精确经过 x[1]。
 */
static inline float hermite(const float *y, float t)
{
    float c0 = y[1];
    float c1 = 0.5f * (y[2] - y[0]);
    float c2 = y[0] - 2.5f * y[1] + 2.0f * y[2] - 0.5f * y[3];
    float c3 = 0.5f * (y[3] - y[0]) + 1.5f * (y[1] - y[2]);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

/*
 * The loop alternates two steps:
 *   - EMIT while frac < 1: the output point lies between hist[1] and hist[2],
 *     so interpolate, then frac += step.
 *   - SHIFT one input frame into the history (through the low-pass when
 *     downsampling); the interpolation point moves one frame closer, so
 *     frac -= 1.
 * It stops when out_cap is reached (leftover input is reported via *in_used,
 * the caller passes it again next time) or when the input is used up. All
 * state (hist, frac, filters) carries over, so calls may split the stream
 * anywhere without a seam. frac is a double: no drift over long files.
 * 循环交替执行两步：
 *   - EMIT（输出），条件为 frac < 1：输出点位于 hist[1] 与 hist[2] 之间，
 *     因此进行插值，然后 frac += step。
 *   - SHIFT（移入）：把一个输入帧移入历史缓冲（降采样时先经过低通滤波）；
 *     插值点因此靠近一帧，所以 frac -= 1。
 * 当达到 out_cap（剩余输入通过 *in_used 报告，调用者下次会再次传入）
 * 或输入用尽时停止。所有状态（hist、frac、滤波器）都会延续，因此调用可以在
 * 任意位置切分数据流而不产生接缝。frac 是 double：处理长文件也不会漂移。
 */
uint32_t rs_process(resampler_t *rs, const int16_t *in, uint32_t in_frames,
                    int16_t *out, uint32_t out_cap, uint32_t *in_used)
{
    uint32_t ch = rs->ch, used = 0, produced = 0;

    if (rs_is_bypass(rs)) {
        uint32_t n = AB_MIN(in_frames, out_cap);
        memcpy(out, in, n * ch * sizeof(int16_t));
        *in_used = n;
        return n;
    }

    for (;;) {
        /* emit while the interpolation point lies between hist[1] and hist[2] */
        /* 当插值点位于 hist[1] 与 hist[2] 之间时输出 */
        while (rs->primed >= 3 && rs->frac < 1.0) {
            if (produced >= out_cap) { *in_used = used; return produced; }
            for (uint32_t c = 0; c < ch; c++) {
                float y = hermite(rs->hist[c], (float)rs->frac);
                out[produced * ch + c] = ab_sat16((int32_t)lrintf(y));
            }
            produced++;
            rs->frac += rs->step;
        }
        if (used >= in_frames) break;
        /* shift one input frame into the history */
        /* 把一个输入帧移入历史缓冲 */
        for (uint32_t c = 0; c < ch; c++) {
            float x = (float)in[used * ch + c];
            if (rs->use_lpf) x = biquad_run(&rs->lpf[c][1], biquad_run(&rs->lpf[c][0], x));
            rs->hist[c][0] = rs->hist[c][1];
            rs->hist[c][1] = rs->hist[c][2];
            rs->hist[c][2] = rs->hist[c][3];
            rs->hist[c][3] = x;
        }
        used++;
        /* priming: after 3 frames hist[1..3] hold x0..x2 (hist[0] is still 0),
         * and the first output is x0 itself at frac = 0
         * 预填充：3 帧之后 hist[1..3] 保存 x0..x2（hist[0] 仍为 0），
         * 第一个输出就是 frac = 0 处的 x0 本身 */
        if (rs->primed < 3) rs->primed++;
        else rs->frac -= 1.0;
    }
    *in_used = used;
    return produced;
}

/* Average of L and R (not the sum), so the result always fits in int16.
 * Mono input is copied as is; in == out is allowed in that case.
 * 取 L 和 R 的平均值（而非求和），因此结果总能放进 int16。
 * 单声道输入原样复制；这种情况下允许 in == out。 */
void rs_mix_mono(const int16_t *in, uint32_t frames, uint32_t ch, int16_t *out)
{
    if (ch == 1u) { if (out != in) memmove(out, in, frames * sizeof(int16_t)); return; }
    for (uint32_t i = 0; i < frames; i++)
        out[i] = (int16_t)(((int32_t)in[2u * i] + in[2u * i + 1u]) / 2);
}
