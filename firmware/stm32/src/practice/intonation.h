/*
 * intonation.h -- compare the MELODY (pitch contour) of the user's attempt
 * with the reference phrase.
 * intonation.h —— 将用户跟读的旋律（MELODY，即音高轮廓）与参考短语进行比较。
 *
 * Why: the word comparison (compare.c) checks WHAT was said, using spectral
 * envelopes that ignore pitch on purpose. Intonation is the other half of
 * sounding natural:
 *   - "You're coming?" rises at the end, "You're coming." falls;
 *   - stressed syllables are higher;
 *   - in tone languages (Mandarin ma1/ma3, Vietnamese) pitch changes the word.
 * 原因：单词比较（compare.c）检查说了"什么"，它使用的频谱包络有意忽略音高。
 * 语调（intonation）是听起来自然的另一半：
 *   - "You're coming?" 句尾上扬，"You're coming." 句尾下降；
 *   - 重读音节音高更高；
 *   - 在声调语言中（普通话 ma1/ma3、越南语），音高会改变词义。
 *
 * How (details and pictures: docs/algorithms.md section 4.10):
 * 做法（细节和图示见 docs/algorithms.md 第 4.10 节）：
 *
 *   1. Every 20 ms frame already carries a pitch estimate (features.c, YIN).
 *      每个 20 ms 帧都已带有音高估计值（features.c，YIN）。
 *   2. Speaker normalisation: each contour is expressed in SEMITONES relative
 *      to that speaker's own median pitch. A man imitating a woman's melody
 *      at half her frequency gets the same contour.
 *      说话人归一化：每条轮廓都以相对于该说话人自身音高中位数的半音
 *      （SEMITONES）表示。男性以女性一半的频率模仿她的旋律，得到的轮廓相同。
 *   3. Octave-error guard: values more than 9 semitones from the median are
 *      treated as unvoiced (YIN occasionally jumps an octave).
 *      八度误差保护：偏离中位数超过 9 个半音的值被视为清音（无声）
 *      （YIN 偶尔会跳一个八度）。
 *   4. Time alignment comes for free: compare.c's DTW path tells, for every
 *      reference frame, which user frame was said at that moment. The two
 *      contours are compared point by point along that path, so a slower or
 *      faster speaker is no problem.
 *      时间对齐是现成的：compare.c 的 DTW 路径给出每个参考帧对应时刻用户
 *      说出的是哪一帧。两条轮廓沿这条路径逐点比较，因此说话较慢或较快
 *      都不成问题。
 *   5. Outputs
 *        pitch_score  100 when the mean deviation is <= 1 semitone,
 *                       0 when it is >= 5 semitones, linear in between,
 *                     minus 25 if the sentence ending goes the wrong way;
 *        end_ref/user direction of the sentence ending (last 35 % of the
 *                     phrase): +1 rises, -1 falls, 0 flat (|change| < 1.5 st);
 *        melody_ref/user[64]  contours for the display and the phone app.
 *      输出
 *        pitch_score  平均偏差 <= 1 个半音时为 100，>= 5 个半音时为 0，
 *                     中间线性插值；若句尾走向错误再减 25；
 *        end_ref/user 句尾（短语最后 35 %）的走向：+1 上扬，-1 下降，
 *                     0 平（|变化| < 1.5 st）；
 *        melody_ref/user[64]  供显示屏和手机 App 使用的轮廓。
 *
 * Hardware-free: builds on the PC for tests/host and tools/abtool.
 * 不依赖硬件：可在 PC 上编译，用于 tests/host 和 tools/abtool。
 */
#ifndef INTONATION_H
#define INTONATION_H

#include "platform.h"
#include "features.h"

struct cmp_result;              /* compare.h */

#define INTO_MIN_PAIRS       10u        /* 200 ms of voiced speech on both sides    / 双方各需 200 ms 浊音语音 */
#define INTO_OUTLIER_ST      9.0f       /* octave-error guard                        / 八度误差保护 */
#define INTO_GOOD_DEV_ST     1.0f       /* deviation that still scores 100           / 仍可得 100 分的偏差 */
#define INTO_BAD_DEV_ST      5.0f       /* deviation that scores 0                   / 得 0 分的偏差 */
#define INTO_END_PART        0.35f      /* "sentence ending" = last 35 % of speech   / "句尾" = 语音的最后 35 % */
#define INTO_END_CHANGE_ST   1.5f       /* rise / fall needs at least this change    / 上扬/下降至少需要这么大的变化 */
#define INTO_END_PENALTY     25.0f      /* score points for a wrong sentence ending  / 句尾走向错误扣的分数 */

/*
 * ref       reference frames, the whole phrase (nref frames)
 * r0, n     the speech region used by compare.c: ref frames r0 .. r0+n-1
 * user      user frames
 * u0, m     the user's speech region
 * uidx[i]   user frame aligned to reference frame r0+i (from the DTW path)
 * out       fills the pitch_* / end_* / melody_* fields of the result
 *
 * ref       参考帧，整条短语（nref 帧）
 * r0, n     compare.c 使用的语音区段：参考帧 r0 .. r0+n-1
 * user      用户帧
 * u0, m     用户的语音区段
 * uidx[i]   与参考帧 r0+i 对齐的用户帧（来自 DTW 路径）
 * out       填写结果中的 pitch_* / end_* / melody_* 字段
 */
void intonation_analyse(const feat_frame_t *ref, uint32_t nref, uint32_t r0, uint32_t n,
                        const feat_frame_t *user, uint32_t u0, uint32_t m,
                        const uint16_t *uidx, struct cmp_result *out);

/* "rises" / "falls" / "flat" for the UI */
/* 供 UI 使用的 "rises"（上扬）/ "falls"（下降）/ "flat"（平） */
const char *intonation_dir_name(int8_t dir);

#endif
