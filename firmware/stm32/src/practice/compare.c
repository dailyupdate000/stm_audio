/* compare.c -- see compare.h and docs/algorithms.md / compare.c —— 参见 compare.h 和 docs/algorithms.md */
/*
 * The heart of the practice check: "where did the user's attempt differ
 * from the original phrase, and how good was it overall?"
 * 练习检查的核心："用户的跟读在哪里与原短语不同，整体表现有多好？"
 *
 * Pipeline (numbers match the step comments in compare_run()):
 *   1. trim leading/trailing silence of both recordings (vad.c)
 *   2. subtract each recording's per-band mean (voice / mic colour)
 *   3. map user frames linearly onto the reference length (global speed)
 *   4. banded DTW (dtw.c) to absorb local timing differences
 *   5. per-reference-frame cost along the path -> adaptive threshold ->
 *      frame classes OK / MISMATCH / MISSING / EXTRA
 *   6. group bad frames into at most 8 segments
 *   7. score 0..100
 *   8. 64-bin timeline for the display / phone
 *   9. melody check on the same path (intonation.c)
 *
 * 处理流程（编号与 compare_run() 中各步骤的注释对应）：
 *   1. 去掉两段录音开头/结尾的静音（vad.c）
 *   2. 减去每段录音各频带的均值（嗓音 / 麦克风音色）
 *   3. 把用户帧线性映射到参考长度上（整体语速）
 *   4. 带状 DTW（dtw.c），吸收局部的时间差异
 *   5. 沿路径计算每个参考帧的代价 -> 自适应阈值 ->
 *      帧类别 OK / MISMATCH / MISSING / EXTRA
 *   6. 把不良帧归并为最多 8 个片段
 *   7. 0..100 打分
 *   8. 供显示屏 / 手机使用的 64 区间时间线
 *   9. 在同一路径上做旋律检查（intonation.c）
 *
 * Units: all costs are in the feature units of 0.5 dB (one byte step), so a
 * cost of 9.0 means a mean band difference of 4.5 dB.
 * 单位：所有代价都以特征单位 0.5 dB（一个字节步长）计，因此代价 9.0 表示
 * 频带平均差 4.5 dB。
 *
 * Memory: ~9 KB of static per-reference-frame arrays (FEAT_MAX_REF = 600
 * frames) in SRAM, plus ~1.1 KB of stack in compare_run(); the 16 KB DTW
 * back-pointer workspace is borrowed from the audio engine (see dtw.c).
 * Runs once per attempt from the main loop (~100-300 ms per practice.h).
 * 内存：SRAM 中约 9 KB 的静态逐参考帧数组（FEAT_MAX_REF = 600 帧），外加
 * compare_run() 中约 1.1 KB 的栈；16 KB 的 DTW 回溯指针工作区借用自音频引擎
 * （见 dtw.c）。每次跟读由主循环运行一次（据 practice.h 约 100-300 ms）。
 *
 * HINT (debugging a bad score): run `abtool compare ref.wav attempt.wav` on a
 * PC (record with keep_attempts=1). compare_debug() exposes the smoothed
 * per-frame cost s_c[] and the class s_kind[]; compare them with `thr`. If
 * correct attempts get red segments everywhere, the median cost is high
 * (different mic/voice): check the band means and the VAD thresholds first.
 * 提示（调试异常得分）：在 PC 上运行 `abtool compare ref.wav attempt.wav`
 * （录音时设置 keep_attempts=1）。compare_debug() 给出平滑后的逐帧代价 s_c[]
 * 和类别 s_kind[]；将它们与 `thr` 比较。如果正确的跟读处处出现红色片段，
 * 说明代价中位数偏高（麦克风/嗓音不同）：先检查频带均值和 VAD 阈值。
 */
#include "compare.h"
#include "dtw.h"
#include "vad.h"
#include "intonation.h"
#include <math.h>
#include <string.h>

/* HINT: tuning. The user-facing knob is `sensitivity` (setting
 * sensitivity_x100, 50..200): it divides thr and hard, so 2.0 halves both
 * thresholds (stricter). Prefer it over editing the constants below, which
 * were tuned together with a sweep over the 12 synthetic cases in tests/host
 * (0 false alarms, 0 misses); re-run that sweep after changing any of them.
 * 提示：调参。面向用户的旋钮是 `sensitivity`（设置项 sensitivity_x100，
 * 50..200）：它同时除 thr 和 hard，因此 2.0 会把两个阈值都减半（更严格）。
 * 优先调整它，而不是修改下面的常量；这些常量是通过对 tests/host 中 12 个合成
 * 用例做扫描共同调出来的（0 误报，0 漏报）；修改其中任何一个后都要重新扫描。 */
const cmp_config_t cmp_default_config = {
    .sensitivity      = 1.0f,
    .rel_threshold    = 1.6f,       /* 1.6x the typical cost of this attempt / 本次跟读典型代价的 1.6 倍 */
    .abs_threshold    = 9.0f,       /* 4.5 dB mean band difference (tuned: tests/host sweep) / 频带平均差 4.5 dB（由 tests/host 扫描调定） */
    .good_cost        = 4.0f,       /* typical for a correct attempt by another voice / 换一个嗓音正确跟读时的典型值 */
    .bad_cost         = 14.0f,      /* typical for a wrong sound / 发音错误时的典型值 */
    .min_seg_frames   = 8u,         /* 160 ms: shorter spikes are coarticulation, not errors / 160 ms：更短的尖峰是协同发音，而非错误 */
    .merge_gap_frames = 5u,         /* 100 ms */
    .step_penalty     = 2.0f,
    .smooth_radius    = 2u,
};

/* Context shared by the DTW callbacks. Frame ranges after trimming:
 * reference frames r0 .. r0+n-1, user frames u0 .. u0+m-1.
 * mr/mu: per-band means of each range (step 2); thr_r/thr_u: each
 * recording's VAD energy threshold (speech if energy >= thr).
 * DTW 回调共享的上下文。去除静音后的帧范围：参考帧 r0 .. r0+n-1，用户帧
 * u0 .. u0+m-1。mr/mu：各范围的逐频带均值（第 2 步）；thr_r/thr_u：各段录音的
 * VAD 能量阈值（energy >= thr 即为语音）。 */
typedef struct {
    const feat_frame_t *ref, *user;
    uint32_t r0, n, u0, m;
    float    mr[FEAT_BANDS], mu[FEAT_BANDS];
    uint8_t  thr_r, thr_u;
} cmp_ctx_t;

/* per reference frame accumulators */
/* 逐参考帧累加器 */
/* Indexed by trimmed reference frame i (0..n-1), filled by path_fn():
 *   s_csum/s_cnt  sum and count of path-cell distances at row i
 *   s_c           smoothed mean cost (step 5), exported by compare_debug()
 *   s_jof         user index of the path at row i (time-normalised, later
 *                 converted to a real user frame index in step 9)
 *   s_miss        path cells where the reference speaks but the user is silent
 *   s_extra       path cells where the user speaks but the reference is silent
 *   s_kind        frame class (enum cmp_kind)
 * 以去除静音后的参考帧 i（0..n-1）为下标，由 path_fn() 填写：
 *   s_csum/s_cnt  第 i 行上路径单元距离的总和与个数
 *   s_c           平滑后的平均代价（第 5 步），由 compare_debug() 导出
 *   s_jof         第 i 行上路径的用户下标（时间归一化的，之后在第 9 步中
 *                 转换为真实的用户帧下标）
 *   s_miss        参考在说话而用户静音的路径单元数
 *   s_extra       用户在说话而参考静音的路径单元数
 *   s_kind        帧类别（enum cmp_kind） */
static float           s_csum[FEAT_MAX_REF], s_c[FEAT_MAX_REF];
static uint16_t        s_cnt[FEAT_MAX_REF], s_jof[FEAT_MAX_REF];
static uint8_t         s_miss[FEAT_MAX_REF], s_extra[FEAT_MAX_REF];   /* saturate at 255 / 在 255 处饱和 */
static uint8_t         s_kind[FEAT_MAX_REF];
static uint32_t        s_dbg_n, s_dbg_r0;

/* Step 3, global speed: DTW runs on an n x n grid. Column jp (0..n-1) is a
 * "time-normalised" user position; it maps to the real user frame
 * u0 + floor(jp * m / n). A user who spoke 1.4x slower (m = 1.4 n) is thus
 * squeezed uniformly, and DTW only has to fix the local differences.
 * 第 3 步，整体语速：DTW 在 n x n 网格上运行。列 jp（0..n-1）是"时间归一化"
 * 的用户位置；它映射到真实的用户帧 u0 + floor(jp * m / n)。因此说得慢 1.4 倍
 * 的用户（m = 1.4 n）会被均匀压缩，DTW 只需修正局部差异。 */
static inline uint32_t umap(const cmp_ctx_t *c, uint32_t jp)
{
    uint32_t j = (uint32_t)(((uint64_t)jp * c->m) / c->n);
    return c->u0 + (j < c->m ? j : c->m - 1u);
}

/*
 * DTW local distance between reference frame i and normalised user column jp.
 *   both silent         -> 1.0 (a cheap, matching pause)
 *   otherwise           -> mean over 20 bands of |(R - mean_R) - (U - mean_U)|
 *   one side silent     -> + 6.0 (= 3 dB) on top, so "talking over a pause"
 *                          or "silent where the original speaks" costs extra
 * Result in 0.5 dB units. A correct attempt by another voice is ~4 (good_cost),
 * a wrong sound ~14 (bad_cost).
 *
 * 参考帧 i 与归一化用户列 jp 之间的 DTW 局部距离。
 *   双方都静音         -> 1.0（代价低的、相匹配的停顿）
 *   其他情况           -> 20 个频带上 |(R - mean_R) - (U - mean_U)| 的平均值
 *   一方静音           -> 在此基础上再 + 6.0（= 3 dB），使"在停顿处说话"或
 *                         "原句在说话处却沉默"额外付出代价
 * 结果单位为 0.5 dB。换一个嗓音正确跟读约为 4（good_cost），发音错误约为
 * 14（bad_cost）。
 */
static float dist_fn(uint32_t i, uint32_t jp, void *vctx)
{
    const cmp_ctx_t *c = (const cmp_ctx_t *)vctx;
    const feat_frame_t *R = &c->ref[c->r0 + i];
    const feat_frame_t *U = &c->user[umap(c, jp)];
    int rs = R->energy >= c->thr_r, us = U->energy >= c->thr_u;
    if (!rs && !us) return 1.0f;                       /* both silent: matching pause / 双方都静音：相匹配的停顿 */
    float s = 0.0f;
    for (uint32_t b = 0; b < FEAT_BANDS; b++)
        s += fabsf(((float)R->band[b] - c->mr[b]) - ((float)U->band[b] - c->mu[b]));
    s *= 1.0f / (float)FEAT_BANDS;
    if (rs != us) s += 6.0f;                           /* one speaks, the other does not / 一方说话，另一方没说 */
    return s;
}

/* DTW path callback: called once per path cell, from the end back to (0,0).
 * Accumulates, per reference frame i, the distances and the speech/silence
 * disagreements of all user columns the path visits on row i (several when
 * the user was slower there, i.e. LEFT steps).
 * DTW 路径回调：每个路径单元调用一次，从终点倒推回 (0,0)。对每个参考帧 i，
 * 累加路径在第 i 行访问的所有用户列的距离以及语音/静音不一致的次数（用户在
 * 该处说得较慢时会有多列，即 LEFT 步）。 */
static void path_fn(uint32_t i, uint32_t jp, int step, float d, void *vctx)
{
    const cmp_ctx_t *c = (const cmp_ctx_t *)vctx;
    (void)step;
    const feat_frame_t *R = &c->ref[c->r0 + i];
    const feat_frame_t *U = &c->user[umap(c, jp)];
    int rs = R->energy >= c->thr_r, us = U->energy >= c->thr_u;
    s_csum[i] += d;
    s_cnt[i]++;
    if (rs && !us && s_miss[i] < 255u) s_miss[i]++;
    if (!rs && us && s_extra[i] < 255u) s_extra[i]++;
    s_jof[i] = (uint16_t)jp;                           /* backtrack runs backwards: ends at smallest j / 回溯是倒着进行的：结束于最小的 j */
}

/* Mean of each band over frames s .. e-1 (the speech region). Subtracting it
 * is cepstral mean normalisation in the log-mel domain: a different voice,
 * microphone or room adds a roughly constant dB offset per band, which this
 * removes. Requires e > s (guaranteed by vad_trim()).
 * 帧 s .. e-1（语音区段）上各频带的均值。减去它就是对数梅尔域中的倒谱均值
 * 归一化：不同的嗓音、麦克风或房间会给每个频带带来大致恒定的 dB 偏移，此操作
 * 可将其去除。要求 e > s（由 vad_trim() 保证）。 */
static void band_means(const feat_frame_t *f, uint32_t s, uint32_t e, float *mean)
{
    for (uint32_t b = 0; b < FEAT_BANDS; b++) {
        float acc = 0.0f;
        for (uint32_t i = s; i < e; i++) acc += (float)f[i].band[b];
        mean[b] = acc / (float)(e - s);
    }
}

/* Median of c[i] over speech frames only, via a histogram in 0.25 steps
 * (0 .. 63.75), so no sorting and no extra array is needed. Costs above
 * 63.75 land in the last bin, which is fine for a median.
 * 仅在语音帧上求 c[i] 的中位数，通过步长 0.25 的直方图（0 .. 63.75）实现，
 * 因此无需排序，也无需额外数组。超过 63.75 的代价落入最后一个区间，对求
 * 中位数来说没有问题。 */
static float median_cost(const float *c, const uint8_t *speech, uint32_t n)
{
    uint16_t hist[256];
    uint32_t total = 0;
    memset(hist, 0, sizeof hist);
    for (uint32_t i = 0; i < n; i++) {
        if (!speech[i]) continue;
        int q = (int)(c[i] * 4.0f + 0.5f);
        hist[AB_CLAMP(q, 0, 255)]++;
        total++;
    }
    if (!total) return 0.0f;
    uint32_t acc = 0;
    for (int q = 0; q < 256; q++) {
        acc += hist[q];
        if (acc * 2u >= total) return (float)q / 4.0f;
    }
    return 64.0f;                                      /* not reached: acc ends at total / 不会执行到：acc 最终等于 total */
}

/* For abtool / host tests: the last run's smoothed cost and frame classes,
 * indexed from the trimmed start (ref_offset = r0 frames into the phrase).
 * 供 abtool / 主机测试使用：上一次运行的平滑代价和帧类别，下标从去除静音后的
 * 起点算起（ref_offset = 距短语开头 r0 帧）。 */
void compare_debug(const float **cost, const uint8_t **kind, uint32_t *n, uint32_t *ref_offset)
{
    *cost = s_c; *kind = s_kind; *n = s_dbg_n; *ref_offset = s_dbg_r0;
}

const char *cmp_kind_name(uint8_t kind)
{
    switch (kind) {
    case CMP_MISMATCH: return "different";
    case CMP_MISSING:  return "missing";
    case CMP_EXTRA:    return "extra";
    case CMP_SILENCE:  return "pause";
    default:           return "ok";
    }
}

/* A candidate error segment: trimmed reference frames s .. e-1, its kind and
 * its weight (how far, on average, its cost exceeds the threshold).
 * 一个候选错误片段：去除静音后的参考帧 s .. e-1、其类别及其权重（其代价平均
 * 超出阈值多少）。 */
typedef struct { uint32_t s, e; uint8_t kind; float weight; } cand_t;

/*
 * Compare the user's attempt with the reference phrase.
 *   ref, nref:   reference feature frames (the whole played phrase)
 *   user, nuser: the user's recorded frames
 *   cfg:         tuning, NULL = cmp_default_config
 *   out:         result (cleared first). Segment times: reference ms from the
 *                start of the phrase, user ms from the start of the recording.
 * Returns out->status (CMP_OK, CMP_NO_SPEECH_USER, CMP_NO_SPEECH_REF,
 * CMP_ERROR). Side effects: overwrites the static per-frame arrays, needs the
 * DTW workspace (dtw_set_workspace) on the target.
 *
 * 将用户的跟读与参考短语进行比较。
 *   ref, nref:   参考特征帧（整条播放的短语）
 *   user, nuser: 用户录音的帧
 *   cfg:         调参配置，NULL = cmp_default_config
 *   out:         结果（先清零）。片段时间：参考时间为距短语开头的 ms，用户时间
 *                为距录音开头的 ms。
 * 返回 out->status（CMP_OK、CMP_NO_SPEECH_USER、CMP_NO_SPEECH_REF、
 * CMP_ERROR）。副作用：覆盖静态逐帧数组；在目标板上需要 DTW 工作区
 * （dtw_set_workspace）。
 */
int compare_run(const feat_frame_t *ref, uint32_t nref,
                const feat_frame_t *user, uint32_t nuser,
                const cmp_config_t *cfg, cmp_result_t *out)
{
    cmp_ctx_t c;
    uint8_t speech[FEAT_MAX_REF];                      /* 1 = reference frame i is speech / 1 = 参考帧 i 是语音 */
    memset(out, 0, sizeof *out);
    if (!cfg) cfg = &cmp_default_config;
    if (nref > FEAT_MAX_REF) nref = FEAT_MAX_REF;

    /* 1. trim silence */
    /* 1. 去除静音 */
    /* Each recording gets its own energy threshold from its own histogram,
     * so a quiet microphone or a loud room does not matter.
     * 每段录音根据自己的直方图得到各自的能量阈值，因此麦克风音量小或房间
     * 嘈杂都不要紧。 */
    uint32_t r0, r1, u0, u1;
    c.thr_r = vad_threshold(ref, nref);
    c.thr_u = vad_threshold(user, nuser);
    if (!nref || !vad_trim(ref, nref, c.thr_r, &r0, &r1)) { out->status = CMP_NO_SPEECH_REF; return out->status; }
    if (!nuser || !vad_trim(user, nuser, c.thr_u, &u0, &u1)) { out->status = CMP_NO_SPEECH_USER; return out->status; }

    c.ref = ref;  c.r0 = r0; c.n = r1 - r0;
    c.user = user; c.u0 = u0; c.m = u1 - u0;
    /* > 1: the user took longer than the original (practice.c shows the
     * inverse, "you 0.71x").
     * > 1：用户比原句用时更长（practice.c 显示的是倒数，"you 0.71x"）。 */
    out->speed_ratio = (float)c.m / (float)c.n;
    out->ref_speech_ms = c.n * FEAT_MS_PER_FRAME;
    out->ref_speech_start_ms = r0 * FEAT_MS_PER_FRAME;      /* lead-in trimmed by the VAD / 被 VAD 去掉的开头部分 */
    out->user_speech_ms = c.m * FEAT_MS_PER_FRAME;

    s_dbg_n = c.n; s_dbg_r0 = r0;

    /* 2. mean normalisation per band */
    /* 2. 逐频带均值归一化 */
    band_means(ref, r0, r1, c.mr);
    band_means(user, u0, u1, c.mu);

    /* 3+4. DTW on (n x n): user index jp is time-normalised to the reference */
    /* 3+4. 在 (n x n) 上做 DTW：用户下标 jp 已按参考做时间归一化 */
    memset(s_csum, 0, c.n * sizeof(float));
    memset(s_cnt, 0, c.n * sizeof(uint16_t));
    memset(s_miss, 0, c.n);
    memset(s_extra, 0, c.n);
    /* Band radius n/6 (about +-17 % local timing slack), at least 15 frames
     * (0.3 s) for short phrases, at most 120 (2.4 s). dtw_align() may shrink
     * it further to fit its 64 K-cell workspace (600 frames -> R <= 54).
     * 带半径取 n/6（约 +-17 % 的局部时间余量），短短语至少 15 帧（0.3 s），
     * 最多 120 帧（2.4 s）。dtw_align() 可能再将其缩小，以适应其 64 K 单元的
     * 工作区（600 帧 -> R <= 54）。 */
    uint32_t radius = AB_CLAMP(c.n / 6u, 15u, 120u);
    float total = dtw_align(c.n, c.n, radius, cfg->step_penalty, dist_fn, &c, path_fn, &c);
    if (total < 0.0f) { out->status = CMP_ERROR; return out->status; }

    /* 5. per-frame cost, smoothed over 5 frames */
    /* 5. 逐帧代价，在 5 帧上平滑 */
    /* (5 = 2 * smooth_radius + 1.) Each frame's mean cost is s_csum / s_cnt;
     * the smoothing loop averages those means over +-smooth_radius frames
     * straight into s_c[]. Every row i has at least one path cell (the path
     * is monotonic and visits every row), so s_cnt[i] >= 1 in practice.
     * （5 = 2 * smooth_radius + 1。）每帧的平均代价为 s_csum / s_cnt；平滑循环
     * 在 +-smooth_radius 帧范围内对这些均值求平均，直接写入 s_c[]。每一行 i
     * 至少有一个路径单元（路径是单调的且经过每一行），所以实际上
     * s_cnt[i] >= 1。 */
    uint32_t n = c.n, nspeech = 0;
    float cost_on_speech = 0.0f;
    for (uint32_t i = 0; i < n; i++)
        speech[i] = ref[r0 + i].energy >= c.thr_r;
    for (uint32_t i = 0; i < n; i++) {
        float acc = 0.0f; uint32_t k = 0;
        for (int d = -(int)cfg->smooth_radius; d <= (int)cfg->smooth_radius; d++) {
            int64_t idx = (int64_t)i + d;
            if (idx >= 0 && idx < (int64_t)n) { acc += s_csum[idx] / (float)AB_MAX(s_cnt[idx], 1u); k++; }
        }
        s_c[i] = acc / (float)k;
        if (speech[i]) { cost_on_speech += s_c[i]; nspeech++; }
    }
    if (!nspeech) { out->status = CMP_NO_SPEECH_REF; return out->status; }
    out->mean_cost = cost_on_speech / (float)nspeech;

    /* Threshold:  thr = max(1.6 * median cost on speech, 9.0) / sensitivity
     *   - the relative part adapts to this speaker/mic: a uniformly
     *     "different" voice raises the median, so not everything turns red;
     *   - the absolute floor (4.5 dB) stops a near-perfect attempt, whose
     *     median is tiny, from reporting noise as errors;
     *   - hard (14 / sensitivity): above this a frame is always wrong, even
     *     if the whole attempt is bad and the median is high.
     * 阈值：thr = max(1.6 * 语音上的代价中位数, 9.0) / sensitivity
     *   - 相对部分适应当前说话人/麦克风：一个整体"不同"的嗓音会抬高中位数，
     *     因此不会全部变红；
     *   - 绝对下限（4.5 dB）防止中位数极小的近乎完美的跟读把噪声报告为错误；
     *   - hard（14 / sensitivity）：超过它的帧一定算错，即使整个跟读都很差、
     *     中位数很高。 */
    float sens = AB_CLAMP(cfg->sensitivity, 0.25f, 4.0f);
    float base = median_cost(s_c, speech, n);
    float thr  = AB_MAX(base * cfg->rel_threshold, cfg->abs_threshold) / sens;
    float hard = cfg->bad_cost / sens;                  /* always bad above this / 超过此值一定算错 */

    /* Classify each reference frame. "Most" = more than half of the path
     * cells on this row (cnt is capped at 255 like the saturating counters).
     *   speech in ref:  MISSING if the user was silent at most of them,
     *                   else MISMATCH if the cost is too high;
     *   pause in ref:   EXTRA if the user spoke at most of them and the cost
     *                   is above thr.
     * 对每个参考帧分类。"多数" = 该行路径单元中超过一半（cnt 像饱和计数器一样
     * 上限为 255）。
     *   参考为语音：若用户在其中多数单元处静音则为 MISSING，
     *               否则若代价过高则为 MISMATCH；
     *   参考为停顿：若用户在其中多数单元处说话且代价高于 thr，则为 EXTRA。 */
    for (uint32_t i = 0; i < n; i++) {
        uint8_t k = CMP_OK_FRAME;
        uint32_t cnt = AB_MAX(s_cnt[i], 1u);
        if (speech[i]) {
            if ((uint32_t)s_miss[i] * 2u > AB_MIN(cnt, 255u))                 k = CMP_MISSING;
            else if (s_c[i] > thr || s_c[i] > hard)    k = CMP_MISMATCH;
        } else if ((uint32_t)s_extra[i] * 2u > AB_MIN(cnt, 255u) && s_c[i] > thr) {
            k = CMP_EXTRA;
        }
        s_kind[i] = k;
    }

    /* 6. group bad frames into segments */
    /* 6. 把不良帧归并为片段 */
    /* From each bad frame, extend the segment while the gap of OK frames
     * since the last bad one is at most merge_gap_frames (100 ms). The
     * segment ends after its last bad frame. Its kind is a majority vote
     * (ties go to MISMATCH, then MISSING). Segments shorter than
     * min_seg_frames (160 ms) are dropped: a single phoneme slip or a
     * coarticulation blip is usually a false alarm.
     * 从每个不良帧开始扩展片段，只要自上一个不良帧以来连续 OK 帧的间隔不超过
     * merge_gap_frames（100 ms）。片段在其最后一个不良帧之后结束。其类别由多数
     * 投票决定（平票时优先 MISMATCH，其次 MISSING）。短于 min_seg_frames
     * （160 ms）的片段被丢弃：单个音素失误或协同发音造成的小波动通常是误报。 */
    cand_t cand[32];
    uint32_t ncand = 0, i = 0;
    while (i < n) {
        if (s_kind[i] == CMP_OK_FRAME) { i++; continue; }
        uint32_t s = i, e = i + 1u, last_bad = i;
        for (uint32_t j = i + 1u; j < n; j++) {
            if (s_kind[j] != CMP_OK_FRAME) { last_bad = j; e = j + 1u; }
            else if (j - last_bad > cfg->merge_gap_frames) break;
        }
        uint32_t votes[4] = { 0, 0, 0, 0 };
        float excess = 0.0f;
        for (uint32_t j = s; j < e; j++) {
            votes[s_kind[j] & 3u]++;
            excess += AB_MAX(s_c[j] - thr, 0.0f);
        }
        uint8_t kind = CMP_MISMATCH;
        if (votes[CMP_MISSING] > votes[kind]) kind = CMP_MISSING;
        if (votes[CMP_EXTRA] > votes[kind])   kind = CMP_EXTRA;
        /* weight = mean excess over thr, relative to thr (0 = just at the
         * threshold, 1 = cost twice the threshold); MISSING gets +1 because
         * a skipped word matters more than a slightly off sound. If more than
         * 32 candidates appear, the rest are dropped like short ones.
         * 权重 = 超出 thr 的平均量相对于 thr 的比例（0 = 恰在阈值上，1 = 代价为
         * 阈值的两倍）；MISSING 额外 +1，因为漏掉一个词比发音稍有偏差更严重。
         * 如果候选超过 32 个，其余的像过短片段一样被丢弃。 */
        if (e - s >= cfg->min_seg_frames && ncand < AB_ARRAY_LEN(cand)) {
            cand[ncand].s = s;
            cand[ncand].e = e;
            cand[ncand].kind = kind;
            cand[ncand].weight = excess / (thr * (float)(e - s)) + (kind == CMP_MISSING ? 1.0f : 0.0f);
            ncand++;
        } else {
            for (uint32_t j = s; j < e; j++) s_kind[j] = CMP_OK_FRAME;   /* too short: ignore / 太短：忽略 */
        }
        i = e;
    }

    /* keep the CMP_MAX_SEGMENTS most important ones, then sort by time */
    /* 保留最重要的 CMP_MAX_SEGMENTS 个，再按时间排序 */
    /* Importance = weight * length; repeatedly remove the least important
     * (swap-with-last, so the order is lost, hence the sort afterwards).
     * 重要性 = 权重 * 长度；反复删除最不重要的一个（与最后一个交换，因此顺序
     * 会被打乱，所以之后要排序）。 */
    while (ncand > CMP_MAX_SEGMENTS) {
        uint32_t w = 0;
        for (uint32_t k = 1; k < ncand; k++)
            if (cand[k].weight * (float)(cand[k].e - cand[k].s) < cand[w].weight * (float)(cand[w].e - cand[w].s)) w = k;
        for (uint32_t j = cand[w].s; j < cand[w].e; j++) s_kind[j] = CMP_OK_FRAME;
        cand[w] = cand[--ncand];
    }
    for (uint32_t a = 1; a < ncand; a++)                 /* insertion sort by start / 按起点插入排序 */
        for (uint32_t b2 = a; b2 > 0 && cand[b2 - 1u].s > cand[b2].s; b2--) {
            cand_t t = cand[b2]; cand[b2] = cand[b2 - 1u]; cand[b2 - 1u] = t;
        }

    /* Segment times. Reference: frame index * 20 ms from the phrase start
     * (r0 adds back the trimmed lead-in). User: the path's user frame at the
     * segment's first and last reference frame. s_jof holds the SMALLEST
     * user column of each row; within one row the path only moves sideways
     * (LEFT steps), so its cells are the contiguous columns
     * s_jof[i] .. s_jof[i] + s_cnt[i] - 1. The user end uses the LARGEST
     * column of the last row, so a user who lingered there (said the wrong
     * sound longer) gets all of it in "listen to yourself", at no extra RAM.
     * Severity 1..3 from the weight (< 0.3 light, < 0.8 medium, else strong).
     * 片段时间。参考：帧下标 * 20 ms，从短语开头算起（r0 把被去掉的开头部分
     * 加回来）。用户：片段第一个和最后一个参考帧处路径对应的用户帧。s_jof 保存
     * 每行最小（SMALLEST）的用户列；在同一行内路径只横向移动（LEFT 步），因此
     * 其单元是连续的列 s_jof[i] .. s_jof[i] + s_cnt[i] - 1。用户结束时间使用
     * 最后一行最大（LARGEST）的列，这样在该处拖长的用户（把错误的音发得更长）
     * 在"听听自己"中能听到全部内容，而且不需额外 RAM。
     * 严重程度 1..3 由权重决定（< 0.3 轻微，< 0.8 中等，否则严重）。 */
    uint32_t bad_frames = 0;
    for (uint32_t k = 0; k < ncand; k++) {
        cmp_segment_t *sg = &out->seg[k];
        sg->ref_start_ms  = (r0 + cand[k].s) * FEAT_MS_PER_FRAME;
        sg->ref_end_ms    = (r0 + cand[k].e) * FEAT_MS_PER_FRAME;
        sg->user_start_ms = umap(&c, s_jof[cand[k].s]) * FEAT_MS_PER_FRAME;
        sg->user_end_ms   = (umap(&c, s_jof[cand[k].e - 1u] + AB_MAX(s_cnt[cand[k].e - 1u], 1u) - 1u) + 1u) * FEAT_MS_PER_FRAME;
        sg->kind          = cand[k].kind;
        sg->severity      = (uint8_t)(cand[k].weight < 0.3f ? 1 : cand[k].weight < 0.8f ? 2 : 3);
        for (uint32_t j = cand[k].s; j < cand[k].e; j++) bad_frames += speech[j];
    }
    out->n_seg = (uint8_t)ncand;

    /* 7. score */
    /* 7. 打分 */
    /*   good_frac = share of reference speech frames NOT inside a reported
     *               segment ("how much was right");
     *   quality   = mean cost mapped linearly: good_cost (4) -> 1,
     *               bad_cost (14) -> 0 ("how close overall"), so a complete
     *               but heavily accented attempt does not reach 100;
     *   score     = 100 * (0.6 good_frac + 0.4 quality), rounded.
     * Example: no segments, mean cost 6 -> 100 * (0.6 + 0.4 * 0.8) = 92.
     *   good_frac = 参考语音帧中不在已报告片段内的比例（"有多少是对的"）；
     *   quality   = 平均代价的线性映射：good_cost (4) -> 1，bad_cost (14) -> 0
     *               （"整体有多接近"），因此完整但口音很重的跟读达不到 100；
     *   score     = 100 * (0.6 good_frac + 0.4 quality)，四舍五入。
     * 示例：没有片段，平均代价 6 -> 100 * (0.6 + 0.4 * 0.8) = 92。 */
    float good_frac = 1.0f - (float)bad_frames / (float)nspeech;
    float quality = (cfg->bad_cost - out->mean_cost) / (cfg->bad_cost - cfg->good_cost);
    quality = AB_CLAMP(quality, 0.0f, 1.0f);
    good_frac = AB_CLAMP(good_frac, 0.0f, 1.0f);
    out->score = (uint8_t)(100.0f * (0.6f * good_frac + 0.4f * quality) + 0.5f);

    /* 8. timeline over the whole reference phrase (including trimmed edges) */
    /* 8. 覆盖整条参考短语的时间线（包括被去掉的首尾部分） */
    /* Each of the 64 bins covers nref/64 frames (at least one). A bin shows
     * the worst thing in it: MISSING > MISMATCH > EXTRA > OK (speech) >
     * SILENCE (pause, or outside the trimmed range).
     * 64 个区间中每个覆盖 nref/64 帧（至少一帧）。区间显示其中最差的情况：
     * MISSING > MISMATCH > EXTRA > OK（语音）> SILENCE（停顿，或在去除静音后的
     * 范围之外）。 */
    for (uint32_t bin = 0; bin < CMP_TIMELINE_BINS; bin++) {
        uint32_t a = (bin * nref) / CMP_TIMELINE_BINS, b = ((bin + 1u) * nref) / CMP_TIMELINE_BINS;
        if (b <= a) b = a + 1u;
        uint8_t v = CMP_SILENCE;
        for (uint32_t f = a; f < b && f < nref; f++) {
            if (f < r0 || f >= r1) continue;
            uint8_t k = s_kind[f - r0];
            if (k == CMP_MISSING) { v = CMP_MISSING; break; }
            if (k == CMP_MISMATCH) v = CMP_MISMATCH;
            else if (k == CMP_EXTRA && v != CMP_MISMATCH) v = CMP_EXTRA;
            else if (v == CMP_SILENCE && speech[f - r0]) v = CMP_OK_FRAME;
        }
        out->timeline[bin] = v;
    }

    /* 9. intonation. s_jof[i] holds the time-normalised user index of the
     * DTW path at reference frame i; turn it into a real user frame index
     * (umap) so intonation.c can read the user's pitch at that moment. The
     * segment times above have already used s_jof, so it can be reused.
     * 9. 语调。s_jof[i] 保存参考帧 i 处 DTW 路径的时间归一化用户下标；把它转换
     * 为真实的用户帧下标（umap），以便 intonation.c 读取用户在该时刻的音高。
     * 上面的片段时间已经用过 s_jof，所以可以复用它。 */
    for (uint32_t k = 0; k < n; k++) s_jof[k] = (uint16_t)umap(&c, s_jof[k]);
    intonation_analyse(ref, nref, r0, n, user, u0, u1 - u0, s_jof, out);

    out->status = CMP_OK;
    return CMP_OK;
}
