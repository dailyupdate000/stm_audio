/*
 * timestretch.c -- WSOLA time-scale modification. See timestretch.h.
 * timestretch.c —— WSOLA 时间尺度修改（变速不变调）。见 timestretch.h。
 *
 * Grain k is the windowed input segment x[c_k .. c_k + N). Output hop k is
 *     y[n] = x[c_{k-1} + hop + n] * w[hop + n]  +  x[c_k + n] * w[n],  n < hop
 * The periodic Hann window satisfies w[n] + w[n + hop] = 1, so when
 * c_k = c_{k-1} + hop (speed 1) the output equals the input exactly.
 * c_k is searched in [p_k - S, p_k + S] around the ideal position
 * p_k = p_{k-1} + speed * hop, maximising the normalised cross-correlation of
 * x[c_k ...] with the natural continuation x[c_{k-1} + hop ...].
 * 颗粒（grain）k 是加窗后的输入片段 x[c_k .. c_k + N)。第 k 个输出跳步（hop）为
 *     y[n] = x[c_{k-1} + hop + n] * w[hop + n]  +  x[c_k + n] * w[n],  n < hop
 * 周期 Hann 窗满足 w[n] + w[n + hop] = 1，因此当 c_k = c_{k-1} + hop
 * （速度 1）时输出与输入完全相同。
 * c_k 在理想位置 p_k = p_{k-1} + speed * hop 附近的 [p_k - S, p_k + S] 范围内
 * 搜索，使 x[c_k ...] 与自然延续 x[c_{k-1} + hop ...] 的归一化互相关最大。
 */
/*
 * Where it sits: audio_engine.c pushes resampled stereo frames at the engine
 * rate (ts_push) and pulls stretched frames (ts_pull), both from the main
 * loop. Nothing here is touched by an interrupt. Background and test results:
 * docs/algorithms.md section 1.
 * 所处位置：audio_engine.c 以引擎采样率推入重采样后的立体声帧（ts_push），
 * 并取出变速后的帧（ts_pull），两者都在主循环中进行。这里的任何内容都不会被
 * 中断访问。背景和测试结果见 docs/algorithms.md 第 1 节。
 *
 * Sizes at 48 kHz (they scale with fs; all in frames):
 *     N = 960 (20 ms grain), hop = 480 (10 ms), search S = 240 (+-5 ms).
 * At 16 kHz: N = 320, hop = 160, S = 80.
 * 48 kHz 时的尺寸（随 fs 等比缩放；单位均为帧）：
 *     N = 960（20 ms 颗粒），hop = 480（10 ms），搜索范围 S = 240（±5 ms）。
 * 16 kHz 时：N = 320，hop = 160，S = 80。
 *
 * Input ring: ts->buf holds TS_BUF_FRAMES (4096) frames addressed by an
 * ABSOLUTE frame index (uint64, counted since ts_reset). The ring slot is
 * index & (TS_BUF_FRAMES - 1). Valid data is [buf_start, buf_end). A grain
 * needs frames up to ideal + S + N, and make_grain() frees everything below
 * min(next_ideal - S, c + hop), so the span a grain needs is at most about
 * N + 2 * S + (speed - 1) * hop: ~1900 frames at speed 2.0 and 48 kHz, well
 * under 4096. The rest of the ring is read-ahead that ts_push may fill.
 * 输入环形缓冲区：ts->buf 保存 TS_BUF_FRAMES（4096）帧，用绝对（ABSOLUTE）帧
 * 索引寻址（uint64，自 ts_reset 起计数）。环形槽位为 index & (TS_BUF_FRAMES - 1)。
 * 有效数据范围是 [buf_start, buf_end)。一个颗粒需要直到 ideal + S + N 的帧，
 * 而 make_grain() 会释放 min(next_ideal - S, c + hop) 以下的所有数据，因此一个
 * 颗粒需要的跨度最多约为 N + 2 * S + (speed - 1) * hop：在速度 2.0、48 kHz 时
 * 约 1900 帧，远小于 4096。环形缓冲区的其余部分是可由 ts_push 填充的预读数据。
 *
 * Output: each make_grain() call produces exactly one hop of output into
 * ts->out, which ts_pull() hands out in pieces of any size.
 * 输出：每次调用 make_grain() 恰好向 ts->out 产生一个 hop 的输出，
 * 由 ts_pull() 以任意大小分块交出。
 *
 * The overlap-add per output hop, in words:
 *     out = (falling half of the PREVIOUS grain, kept in ts->overlap)
 *         + (rising half of the CURRENT grain, x[c + n] * w[n]).
 * Then the falling half of the current grain (x[c + hop + n] * w[hop + n]) is
 * stored as the next overlap.
 * 每个输出 hop 的重叠相加（overlap-add），用文字描述：
 *     out = （上一个（PREVIOUS）颗粒的下降半部分，保存在 ts->overlap 中）
 *         + （当前（CURRENT）颗粒的上升半部分，x[c + n] * w[n]）。
 * 然后把当前颗粒的下降半部分（x[c + hop + n] * w[hop + n]）保存为下一次的 overlap。
 *
 * HINT: tuning. The grain (fs / 50 = 20 ms) and search (N / 4 = 5 ms) are set
 *       in ts_init(). Longer grains suit music and low voices but echo more
 *       on speech; a wider search finds better joins for low-pitched voices
 *       but costs CPU linearly and needs a bigger TS_BUF_FRAMES. Check any
 *       change with the PC tests (length, 440 Hz pitch, bit-exact at 1.0).
 * 提示：调参。颗粒（fs / 50 = 20 ms）和搜索范围（N / 4 = 5 ms）在 ts_init() 中
 *       设置。较长的颗粒适合音乐和低沉的嗓音，但在语音上回声更明显；较宽的
 *       搜索范围能为低音高嗓音找到更好的拼接点，但 CPU 开销线性增加，并且需要
 *       更大的 TS_BUF_FRAMES。任何改动都要用 PC 测试检查（长度、440 Hz 音高、
 *       1.0 时逐位一致）。
 * HINT: "phasey" or doubled transients at high speed are a known WSOLA
 *       limit, not a bug (docs/algorithms.md section 1, "Limits").
 * 提示：高速时出现“相位感”（phasey）或瞬态重复是 WSOLA 的已知局限，
 *       不是 bug（见 docs/algorithms.md 第 1 节 "Limits"）。
 */
#include "timestretch.h"
#include <math.h>
#include <string.h>

#define TS_PI 3.14159265358979f

/* Pointer to the first channel of the frame with absolute index abs_idx.
 * The mask works because TS_BUF_FRAMES is a power of two. No range check.
 * 指向绝对索引为 abs_idx 的帧的第一个声道的指针。
 * 之所以可以用掩码，是因为 TS_BUF_FRAMES 是 2 的幂。不做范围检查。 */
static inline const int16_t *frame_ptr(const ts_t *ts, uint64_t abs_idx)
{
    return &ts->buf[(uint32_t)(abs_idx & (TS_BUF_FRAMES - 1u)) * ts->ch];
}

/* Mono sample (sum of channels) at absolute frame index; zero outside data.
 * 绝对帧索引处的单声道采样（各声道之和）；数据范围之外为零。 */
/* The sum (not the average) is fine: it only feeds the correlation search,
 * whose result does not depend on scale, and int32 cannot overflow.
 * 用和（而不是平均值）没有问题：它只用于相关搜索，而搜索结果与幅度缩放无关，
 * 并且 int32 不会溢出。 */
static inline int32_t mono_at(const ts_t *ts, uint64_t abs_idx)
{
    if (abs_idx < ts->buf_start || abs_idx >= ts->buf_end) return 0;
    const int16_t *p = frame_ptr(ts, abs_idx);
    return ts->ch == 2u ? (int32_t)p[0] + p[1] : p[0];
}

/* One channel of one frame; zero outside [buf_start, buf_end). The zeros are
 * what pads the tail when flushing at end of file.
 * 某一帧的一个声道；在 [buf_start, buf_end) 之外为零。文件结束冲刷（flush）时，
 * 正是这些零填充了尾部。 */
static inline int16_t sample_at(const ts_t *ts, uint64_t abs_idx, uint32_t c)
{
    if (abs_idx < ts->buf_start || abs_idx >= ts->buf_end) return 0;
    return frame_ptr(ts, abs_idx)[c];
}

/*
 * Set up for sample rate fs (clamped to TS_MAX_FS) and 1..TS_MAX_CH
 * channels. Clears everything, including the input ring (which may have been
 * lent out as scratch by the audio engine). Speed starts at 1.0.
 * 按采样率 fs（限制在 TS_MAX_FS 以内）和 1..TS_MAX_CH 个声道进行初始化。
 * 清除所有内容，包括输入环形缓冲区（它可能曾被音频引擎借出作为临时工作区）。
 * 速度初始为 1.0。
 */
void ts_init(ts_t *ts, uint32_t fs, uint32_t channels)
{
    memset(ts, 0, sizeof *ts);
    if (fs > TS_MAX_FS) fs = TS_MAX_FS;
    if (channels < 1u) channels = 1u;
    if (channels > TS_MAX_CH) channels = TS_MAX_CH;
    ts->fs = fs;
    ts->ch = channels;
    /* N = 20 ms, forced even so hop = N / 2 is exact
     * N = 20 ms，强制为偶数，使 hop = N / 2 精确 */
    ts->N = (fs / 50u) & ~1u;
    if (ts->N > TS_MAX_N) ts->N = TS_MAX_N;
    if (ts->N < 16u) ts->N = 16u;
    ts->hop = ts->N / 2u;
    ts->search = ts->N / 4u;                       /* +-5 ms / ±5 ms */
    /* PERIODIC Hann (divide by N, not N - 1): only this form makes
     * w[n] + w[n + N/2] = 1 exactly, which gives constant gain and the
     * bit-exact pass-through at speed 1.
     * 周期（PERIODIC）Hann 窗（除以 N，而不是 N - 1）：只有这种形式才能使
     * w[n] + w[n + N/2] = 1 精确成立，从而得到恒定增益，以及速度 1 时的
     * 逐位一致直通。 */
    for (uint32_t n = 0; n < ts->N; n++)           /* periodic Hann / 周期 Hann 窗 */
        ts->win[n] = 0.5f - 0.5f * cosf(2.0f * TS_PI * (float)n / (float)ts->N);
    ts->speed = 1.0f;
    ts_reset(ts);
}

/* Forget all audio (after a seek). Keeps fs, channels, window and speed.
 * 丢弃所有音频（在跳转之后）。保留 fs、声道数、窗函数和速度。 */
void ts_reset(ts_t *ts)
{
    ts->buf_start = ts->buf_end = 0;
    ts->ideal_pos = 0.0;
    ts->prev_pos = 0;
    ts->have_prev = 0;
    ts->out_len = ts->out_rd = 0;
    ts->flushing = 0;
    ts->frames_out = 0;
    memset(ts->overlap, 0, sizeof ts->overlap);
}

/* Takes effect at the next grain (every hop = 10 ms), so knob changes are
 * smooth: ideal_pos simply advances by a different amount from then on.
 * 在下一个颗粒时生效（每个 hop = 10 ms），因此旋钮调节是平滑的：
 * 从那时起 ideal_pos 只是以不同的步长前进。 */
void ts_set_speed(ts_t *ts, float speed)
{
    ts->speed = AB_CLAMP(speed, TS_SPEED_MIN, TS_SPEED_MAX);
}

float ts_get_speed(const ts_t *ts) { return ts->speed; }

/* Free frames in the input ring.
 * 输入环形缓冲区中的空闲帧数。 */
uint32_t ts_space(const ts_t *ts)
{
    return TS_BUF_FRAMES - (uint32_t)(ts->buf_end - ts->buf_start);
}

/* Copy up to `frames` interleaved frames into the ring; returns how many were
 * accepted (fewer when the ring is full: push the rest after a ts_pull).
 * 把最多 `frames` 个交织帧复制到环形缓冲区；返回实际接收的帧数
 * （缓冲区满时会更少：在 ts_pull 之后再推入剩余部分）。 */
uint32_t ts_push(ts_t *ts, const int16_t *in, uint32_t frames)
{
    uint32_t space = ts_space(ts);
    if (frames > space) frames = space;
    for (uint32_t i = 0; i < frames; i++) {
        int16_t *dst = &ts->buf[(uint32_t)((ts->buf_end + i) & (TS_BUF_FRAMES - 1u)) * ts->ch];
        for (uint32_t c = 0; c < ts->ch; c++) dst[c] = in[i * ts->ch + c];
    }
    ts->buf_end += frames;
    return frames;
}

/* End of input: from now on grains are made even when the ring does not
 * reach `need` yet; missing frames read as zero (see sample_at).
 * 输入结束：从此时起，即使环形缓冲区中的数据还不到 `need`，也会生成颗粒；
 * 缺失的帧读作零（见 sample_at）。 */
void ts_flush(ts_t *ts) { ts->flushing = 1; }

/* Start (absolute input frame) of the grain whose rising half was output
 * last. The audio engine converts it to ms for the position display.
 * 最近一次输出了上升半部分的颗粒的起点（绝对输入帧）。音频引擎把它换算成
 * 毫秒用于位置显示。 */
uint64_t ts_source_pos(const ts_t *ts) { return ts->prev_pos; }

/* Normalised correlation of candidate start c against reference start r,
 * over len frames with the given sample step. Returns corr / sqrt(energy).
 * 候选起点 c 与参考起点 r 在 len 帧上、按给定采样步长计算的归一化相关。
 * 返回 corr / sqrt(energy)。 */
/*
 * Only the candidate's energy is in the denominator: the reference r is the
 * same for every candidate, so dividing by its energy too would not change
 * which candidate wins. yy starts at 1e-3 to avoid 0/0 on silence. A step of
 * 2 or 4 uses every 2nd / 4th frame: fine for speech, whose pitch periods
 * are much longer than 4 frames, and 2-4x cheaper.
 * 分母中只有候选片段的能量：参考 r 对所有候选都相同，所以再除以它的能量
 * 也不会改变哪个候选胜出。yy 从 1e-3 开始，以避免静音时出现 0/0。步长为
 * 2 或 4 表示每隔 2 / 4 帧取一帧：对语音来说足够了，因为语音的基音周期远长于
 * 4 帧，而且开销降低 2-4 倍。
 */
static float ncc(const ts_t *ts, uint64_t c, uint64_t r, uint32_t len, uint32_t step)
{
    float xy = 0.0f, yy = 1e-3f;
    for (uint32_t n = 0; n < len; n += step) {
        float a = (float)mono_at(ts, r + n);
        float b = (float)mono_at(ts, c + n);
        xy += a * b;
        yy += b * b;
    }
    return xy / sqrtf(yy);
}

/*
 * Choose the start c_k of the next grain near `ideal`.
 *   natural = prev_pos + hop: where the previous grain's waveform continues.
 *   Candidates: [ideal - S, ideal + S], clipped to data still in the ring.
 * Two-stage search to save CPU:
 *   coarse: every 2nd candidate, correlation on every 4th frame;
 *   refine: every candidate within +-2 of the coarse best, every 2nd frame.
 * The correlation length is one hop (10 ms): the part that will overlap.
 * Cost at 48 kHz: about 240 coarse candidates x 120 MACs + 5 x 240 MACs per
 * grain, i.e. roughly 3 M multiply-adds per second.
 * 在 `ideal` 附近选择下一个颗粒的起点 c_k。
 *   natural = prev_pos + hop：上一个颗粒的波形自然延续的位置。
 *   候选范围：[ideal - S, ideal + S]，并裁剪到环形缓冲区中仍有的数据。
 * 两级搜索以节省 CPU：
 *   粗搜（coarse）：每隔一个候选，相关计算每 4 帧取一帧；
 *   细搜（refine）：粗搜最佳点 ±2 内的每个候选，每 2 帧取一帧。
 * 相关长度为一个 hop（10 ms）：即将要重叠的部分。
 * 48 kHz 时的开销：每个颗粒约 240 个粗搜候选 x 120 次乘加 + 5 x 240 次乘加，
 * 即每秒约 3 M 次乘加。
 */
static uint64_t choose_grain(const ts_t *ts, uint64_t ideal)
{
    if (!ts->have_prev) return ideal;

    uint64_t natural = ts->prev_pos + ts->hop;
    uint64_t lo = ideal > ts->search ? ideal - ts->search : 0u;
    if (lo < ts->buf_start) lo = ts->buf_start;
    uint64_t hi = ideal + ts->search;
    if (hi < lo) hi = lo;

    /* exact continuation available and in range -> perfect splice, skip search
     * 精确延续可用且在范围内 -> 完美拼接，跳过搜索 */
    /* (exact float compare on purpose: only a true 1.00 takes this path,
     * which is what makes 1.00x bit-exact and nearly free in CPU)
     * （故意使用精确的浮点比较：只有真正的 1.00 才走这条路径，
     * 这正是 1.00x 能逐位一致且几乎不耗 CPU 的原因） */
    if (natural >= lo && natural <= hi && ts->speed == 1.0f) return natural;

    uint32_t len = ts->hop;
    uint64_t best = ideal < lo ? lo : ideal;
    float best_v = -1e30f;

    for (uint64_t c = lo; c <= hi; c += 2u) {               /* coarse / 粗搜 */
        float v = ncc(ts, c, natural, len, 4u);
        if (v > best_v) { best_v = v; best = c; }
    }
    uint64_t c0 = best > lo + 2u ? best - 2u : lo;
    uint64_t c1 = best + 2u < hi ? best + 2u : hi;
    best_v = -1e30f;
    for (uint64_t c = c0; c <= c1; c++) {                   /* refine / 细搜 */
        float v = ncc(ts, c, natural, len, 2u);
        if (v > best_v) { best_v = v; best = c; }
    }
    return best;
}

/* Produce one output hop into ts->out. Returns 0 if more input is needed.
 * 向 ts->out 产生一个 hop 的输出。如果需要更多输入则返回 0。 */
/*
 * Steps: check that every frame the search and the grain might read is in
 * the ring; pick c (choose_grain); overlap-add one hop; advance ideal_pos by
 * speed * hop; free input that no later grain can need.
 * 步骤：检查搜索和颗粒可能读取的每一帧都在环形缓冲区中；选出 c（choose_grain）；
 * 重叠相加一个 hop；把 ideal_pos 前移 speed * hop；释放之后任何颗粒都不再需要的输入。
 */
static int make_grain(ts_t *ts)
{
    uint64_t ideal = (uint64_t)(ts->ideal_pos + 0.5);
    uint64_t need = ideal + ts->search + ts->N;              /* farthest frame read / 读取的最远帧 */

    if (ts->buf_end < need && !ts->flushing) return 0;
    /* At end of input: stop once the natural continuation lies entirely past
     * the data (only zeros would follow). The last falling half still held in
     * ts->overlap (<= 10 ms) is not emitted.
     * 输入结束时：一旦自然延续完全超出数据范围（之后只会是零）就停止。
     * 仍保存在 ts->overlap 中的最后一个下降半部分（<= 10 ms）不会输出。 */
    if (ts->flushing && ts->have_prev && ts->prev_pos + ts->hop >= ts->buf_end) return 0;

    uint64_t c = choose_grain(ts, ideal);
    uint32_t hop = ts->hop, ch = ts->ch;

    /* Overlap-add in float, then round to nearest (lrintf) and saturate.
     * Rounding matters: at speed 1 the two window halves sum to 1 within
     * float error, so rounding restores the exact int16 input.
     * 用浮点数做重叠相加，然后四舍五入到最近值（lrintf）并饱和。
     * 舍入很重要：速度 1 时两半窗之和在浮点误差范围内等于 1，
     * 因此舍入能恢复出精确的 int16 输入。 */
    for (uint32_t n = 0; n < hop; n++) {
        float w0 = ts->win[n], w1 = ts->win[hop + n];
        for (uint32_t k = 0; k < ch; k++) {
            float y = ts->overlap[n * ch + k] + w0 * (float)sample_at(ts, c + n, k);
            ts->out[n * ch + k] = ab_sat16((int32_t)lrintf(y));
            ts->overlap[n * ch + k] = w1 * (float)sample_at(ts, c + hop + n, k);
        }
    }
    ts->out_len = hop;
    ts->out_rd = 0;
    ts->frames_out += hop;

    ts->prev_pos = c;
    ts->have_prev = 1;
    /* double, so the fractional part of speed * hop never drifts over a long
     * file (float would lose sub-frame precision after a few minutes)
     * 使用 double，使 speed * hop 的小数部分在长文件中也不会漂移
     * （float 在几分钟后就会丢失亚帧精度） */
    ts->ideal_pos += (double)ts->speed * (double)hop;

    /* free input that no future grain can touch
     * 释放以后任何颗粒都不会访问的输入 */
    /* The next search starts at next_ideal - S, and the next correlation
     * reference starts at natural = c + hop; keep from the lower of the two.
     * 下一次搜索从 next_ideal - S 开始，下一次相关的参考起点为 natural = c + hop；
     * 从两者中较小的那个开始保留。 */
    uint64_t next_ideal = (uint64_t)(ts->ideal_pos + 0.5);
    uint64_t keep = next_ideal > ts->search ? next_ideal - ts->search : 0u;
    if (c + hop < keep) keep = c + hop;
    if (keep > ts->buf_end) keep = ts->buf_end;
    if (keep > ts->buf_start) ts->buf_start = keep;
    return 1;
}

/*
 * Copy up to max_frames stretched frames to out (interleaved, ts->ch
 * channels), making new grains as needed. Returns the number written; less
 * than max_frames means "push more input" (or, after ts_flush, the end).
 * 把最多 max_frames 个变速后的帧复制到 out（交织，ts->ch 个声道），按需生成
 * 新颗粒。返回写入的帧数；少于 max_frames 表示“需要推入更多输入”
 * （或者在 ts_flush 之后表示已结束）。
 */
uint32_t ts_pull(ts_t *ts, int16_t *out, uint32_t max_frames)
{
    uint32_t done = 0;
    while (done < max_frames) {
        if (ts->out_rd >= ts->out_len) {
            if (!make_grain(ts)) break;
        }
        uint32_t n = AB_MIN(ts->out_len - ts->out_rd, max_frames - done);
        memcpy(&out[done * ts->ch], &ts->out[ts->out_rd * ts->ch], n * ts->ch * sizeof(int16_t));
        ts->out_rd += n;
        done += n;
    }
    return done;
}
