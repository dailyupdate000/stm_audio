/*
 * compare.h -- compare a user's spoken attempt with the reference phrase.
 * compare.h —— 把用户的口语尝试与参考短语进行比较。
 *
 *   cmp_result_t r;
 *   compare_run(ref, nref, user, nuser, &cmp_default_config, &r);
 *   r.score          0..100
 *   r.seg[k]         incorrect parts, in reference AND user time (ms)
 *   r.timeline[64]   per-bin status, drawn as a bar on the OLED
 *
 *   r.score          0..100
 *   r.seg[k]         错误部分，同时给出参考时间和（AND）用户时间（ms）
 *   r.timeline[64]   每个分箱（bin）的状态，在 OLED 上画成一条横条
 *
 * Steps (see docs/algorithms.md for the full explanation):
 *   1. trim silence (VAD) on both sides
 *   2. per-band mean normalisation (removes microphone / voice colour)
 *   3. linear time normalisation of the user to the reference length
 *      (absorbs the global speed difference, e.g. user at 0.7x or 1.4x)
 *   4. banded DTW (absorbs local speed differences)
 *   5. per-reference-frame cost along the path -> adaptive threshold ->
 *      segments of type MISMATCH / MISSING / EXTRA
 *   6. score (words)
 *   7. intonation: the pitch contours are compared along the same DTW path
 *      (practice/intonation.c) -> pitch_score, sentence ending, melody[]
 * 步骤（完整说明见 docs/algorithms.md）：
 *   1. 去除两段录音首尾的静音（VAD）
 *   2. 逐频带均值归一化（消除麦克风/嗓音音色的影响）
 *   3. 把用户录音线性时间归一化到参考长度
 *      （吸收整体语速差异，例如用户为 0.7x 或 1.4x）
 *   4. 带限 DTW（banded DTW，吸收局部语速差异）
 *   5. 沿路径计算每个参考帧的代价 -> 自适应阈值 ->
 *      得到 MISMATCH / MISSING / EXTRA 类型的片段
 *   6. 评分（单词）
 *   7. 语调：沿同一条 DTW 路径比较音高曲线
 *      （practice/intonation.c）-> pitch_score、句末语调、melody[]
 */
#ifndef COMPARE_H
#define COMPARE_H

#include "platform.h"
#include "features.h"

#define CMP_MAX_SEGMENTS  8u
#define CMP_TIMELINE_BINS 64u

enum cmp_status {
    CMP_OK = 0,
    CMP_NO_SPEECH_USER = 1,     /* user said nothing / mic not working / 用户没有说话或麦克风不工作 */
    CMP_NO_SPEECH_REF  = 2,     /* reference phrase is silence / music only / 参考短语只有静音或音乐 */
    CMP_ERROR          = 3,
};

enum cmp_kind {                 /* also used in timeline[] / 也用于 timeline[] */
    CMP_OK_FRAME  = 0,
    CMP_MISMATCH  = 1,          /* sounds different: wrong word / pronunciation / 听起来不同：单词或发音错误 */
    CMP_MISSING   = 2,          /* reference has speech, user was silent / 参考有语音，用户却没出声 */
    CMP_EXTRA     = 3,          /* user spoke where the reference is silent / 参考静音处用户却说了话 */
    CMP_SILENCE   = 4,          /* timeline only: pause in the reference / 仅用于时间轴：参考中的停顿 */
};

typedef struct {
    uint32_t ref_start_ms, ref_end_ms;      /* relative to start of reference phrase / 相对于参考短语的起点 */
    uint32_t user_start_ms, user_end_ms;    /* relative to start of user recording / 相对于用户录音的起点 */
    uint8_t  kind;                          /* enum cmp_kind                         */
    uint8_t  severity;                      /* 1 light .. 3 strong / 1 轻微 .. 3 严重 */
} cmp_segment_t;

#define CMP_PITCH_NONE  (-128)          /* melody bin without voiced speech / 没有浊音语音的旋律分箱 */

typedef struct cmp_result {
    uint8_t  status;                        /* enum cmp_status */
    uint8_t  score;                         /* 0..100          */
    uint8_t  n_seg;
    cmp_segment_t seg[CMP_MAX_SEGMENTS];
    float    speed_ratio;                   /* user duration / reference duration / 用户时长 / 参考时长 */
    float    mean_cost;                     /* average distance on speech (0.5 dB units) / 语音部分的平均距离（单位 0.5 dB） */
    uint32_t ref_speech_ms, user_speech_ms;
    uint32_t ref_speech_start_ms;           /* where speech starts in the reference phrase / 参考短语中语音开始的位置 */
    uint8_t  timeline[CMP_TIMELINE_BINS];   /* enum cmp_kind per bin, over the reference / 覆盖参考短语，每个分箱一个 enum cmp_kind */

    /* ---- intonation (melody), filled by intonation_analyse() ---- */
    /* 语调（旋律），由 intonation_analyse() 填充 */
    uint8_t  pitch_valid;                   /* 0: too little voiced speech to judge / 0：浊音语音太少，无法判断 */
    uint8_t  pitch_score;                   /* 0..100                                 */
    float    pitch_dev_st;                  /* mean |difference| in semitones / 平均 |差值|，单位为半音 */
    int8_t   end_ref, end_user;             /* sentence ending: +1 rise, -1 fall, 0 flat / 句末语调：+1 上升，-1 下降，0 平 */
    /* contours over the same 64 bins as timeline[], half-semitones relative to
     * each speaker's median pitch, CMP_PITCH_NONE where unvoiced
     * 音高曲线，使用与 timeline[] 相同的 64 个分箱，单位为半个半音（half-semitone），
     * 相对于各自说话人的音高中位数；清音处为 CMP_PITCH_NONE */
    int8_t   melody_ref[CMP_TIMELINE_BINS];
    int8_t   melody_user[CMP_TIMELINE_BINS];
} cmp_result_t;

typedef struct {
    float sensitivity;          /* 0.5 (lenient) .. 2.0 (strict), default 1.0 / 0.5（宽松）.. 2.0（严格），默认 1.0 */
    float rel_threshold;        /* bad if cost > baseline * rel_threshold / 代价 > baseline * rel_threshold 时判为错误 */
    float abs_threshold;        /* ... and cost > abs_threshold (0.5 dB units) / ……并且代价 > abs_threshold（单位 0.5 dB） */
    float good_cost, bad_cost;  /* score mapping of mean cost / 平均代价到分数的映射 */
    uint32_t min_seg_frames;    /* shortest reported segment (20 ms frames) / 报告的最短片段（20 ms 帧） */
    uint32_t merge_gap_frames;  /* merge segments closer than this / 间隔小于此值的片段会被合并 */
    float step_penalty;         /* DTW non-diagonal penalty / DTW 非对角步惩罚 */
    uint32_t smooth_radius;     /* cost smoothing: +- frames / 代价平滑：± 帧数 */
} cmp_config_t;

extern const cmp_config_t cmp_default_config;

int compare_run(const feat_frame_t *ref, uint32_t nref,
                const feat_frame_t *user, uint32_t nuser,
                const cmp_config_t *cfg, cmp_result_t *out);

const char *cmp_kind_name(uint8_t kind);
/* Last run's smoothed per-frame cost and class (for abtool -v / tuning).
 * 上一次运行得到的平滑后的逐帧代价和分类（用于 abtool -v / 调参）。 */
void compare_debug(const float **cost, const uint8_t **kind, uint32_t *n, uint32_t *ref_offset);

#endif
