/*
 * intonation.c -- melody comparison. The "why" and the overall method are in
 * intonation.h; this file explains each step where it happens.
 * intonation.c —— 旋律比较。“为什么”以及整体方法见 intonation.h；
 * 本文件在每一步发生的地方解释该步骤。
 *
 * Place in the pipeline: called at the end of compare_run() (compare.c),
 * after the word comparison, with the DTW path already turned into
 * uidx[i] = "user frame spoken at the same moment as reference frame r0+i".
 * Input is the pitch byte of every feature frame (features.c, YIN, quarter
 * semitones above 50 Hz, 0 = unvoiced). Nothing is recomputed from audio.
 * 在处理流程中的位置：在 compare_run()（compare.c）末尾、单词比较之后调用，
 * 此时 DTW 路径已经转换为 uidx[i] = “与参考帧 r0+i 同一时刻说出的用户帧”。
 * 输入是每个特征帧的音高字节（features.c，YIN 算法，以 50 Hz 为基准的
 * 四分之一半音，0 = 清音）。不会从音频重新计算任何东西。
 *
 * Memory: no static state; ~0.5 KB of stack (the median histogram).
 * Cost: a few passes over at most 600 frames, negligible next to the DTW.
 * 内存：没有静态状态；约 0.5 KB 栈（中位数直方图）。
 * 开销：对最多 600 帧遍历几次，与 DTW 相比可以忽略。
 *
 * Units used below: "st" = semitones (12 per octave, 1 st ~ 6 % in
 * frequency); "half-st" = half semitones (the display/phone format).
 * 下文使用的单位："st" = 半音（每个八度 12 个，1 st 约等于频率的 6 %）；
 * "half-st" = 半个半音（显示/手机使用的格式）。
 *
 * HINT (tuning, all constants in intonation.h):
 *   - melody score too harsh with real voices: raise INTO_BAD_DEV_ST (5 -> 6)
 *     and/or INTO_GOOD_DEV_ST (1 -> 1.5);
 *   - "ending should rise" for endings that do rise a little: lower
 *     INTO_END_CHANGE_ST (1.5), or make INTO_END_PART longer;
 *   - "melody not measured" too often: the pitch tracker finds too few voiced
 *     frames; see YIN_THRESHOLD in features.c, or lower INTO_MIN_PAIRS.
 * Re-run tests/host test_intonation after any change.
 * 提示（调参，所有常量都在 intonation.h 中）：
 *   - 对真实嗓音旋律评分过严：调大 INTO_BAD_DEV_ST（5 -> 6）
 *     和/或 INTO_GOOD_DEV_ST（1 -> 1.5）；
 *   - 句末确实略有上升却仍提示 "ending should rise"（句末应上升）：调小
 *     INTO_END_CHANGE_ST（1.5），或加长 INTO_END_PART；
 *   - 经常出现 "melody not measured"（未测得旋律）：音高跟踪器找到的浊音帧
 *     太少；见 features.c 中的 YIN_THRESHOLD，或调小 INTO_MIN_PAIRS。
 * 任何改动之后都要重新运行 tests/host 中的 test_intonation。
 */
#include "intonation.h"
#include "compare.h"
#include <math.h>
#include <string.h>

/* Median of the voiced pitch bytes of frames [a, b): a 256-bin histogram is
 * cheaper than sorting and exact for byte values. Returns 0 if none voiced.
 * 帧 [a, b) 中浊音音高字节的中位数：256 个分箱的直方图比排序更省，并且对
 * 字节值是精确的。如果没有浊音帧则返回 0。 */
/* (For an even count this returns the lower of the two middle values.)
 * （个数为偶数时，返回两个中间值中较小的那个。） */
static uint8_t median_pitch(const feat_frame_t *f, uint32_t a, uint32_t b)
{
    uint16_t hist[256];
    uint32_t total = 0, acc = 0;
    memset(hist, 0, sizeof hist);
    for (uint32_t i = a; i < b; i++)
        if (f[i].pitch != FEAT_PITCH_NONE) { hist[f[i].pitch]++; total++; }
    if (!total) return 0;
    for (int q = 1; q < 256; q++) {                 /* bin 0 = unvoiced, never filled / 分箱 0 = 清音，从不填充 */
        acc += hist[q];
        if (acc * 2u >= total) return (uint8_t)q;
    }
    return 0;
}

/* Pitch of a frame in semitones relative to the speaker's median, or NAN if
 * unvoiced or implausible (more than INTO_OUTLIER_ST away: an octave jump of
 * the pitch tracker rather than real speech).
 * 某一帧相对于说话人音高中位数的音高（单位半音）；如果是清音或不合理
 * （偏离超过 INTO_OUTLIER_ST：这是音高跟踪器的八度跳变，而不是真实语音）则为 NAN。 */
/* NAN is used as "no value" all through this file; test it with isnan().
 * 本文件中始终用 NAN 表示“无值”；用 isnan() 检测。 */
static float rel_st(const feat_frame_t *f, float median_st)
{
    if (f->pitch == FEAT_PITCH_NONE) return NAN;
    float st = feat_pitch_semitones(f->pitch) - median_st;
    return fabsf(st) > INTO_OUTLIER_ST ? NAN : st;
}

/* Semitones -> half-semitone byte for melody_ref/user[], rounded half away
 * from zero. Clamped to -127..127 because -128 is CMP_PITCH_NONE.
 * 半音 -> melody_ref/user[] 使用的半个半音字节，四舍五入（0.5 远离零取整）。
 * 限制在 -127..127，因为 -128 是 CMP_PITCH_NONE。 */
static int8_t to_half_st(float st)
{
    float h = st * 2.0f;
    h = h < -127.0f ? -127.0f : h > 127.0f ? 127.0f : h;
    return (int8_t)(h >= 0.0f ? h + 0.5f : h - 0.5f);
}

/* Least-squares slope of y over x, multiplied by the x span: the change of
 * the fitted line from the first to the last point ("how much did it rise").
 * A regression line is robust against one or two odd frames, unlike a
 * simple last-minus-first.
 * y 对 x 的最小二乘斜率乘以 x 的跨度：即拟合直线从第一个点到最后一个点的
 * 变化量（“上升了多少”）。回归直线对一两个异常帧不敏感，而简单的
 * “末值减首值”则不然。 */
/* Running sums for the fit: sx = sum x, sy = sum y, sxx = sum x^2,
 * sxy = sum x*y, n points; x0/x1 = first and last x added (the span).
 * x is the reference frame index (20 ms steps), y is in semitones.
 * 拟合用的累加和：sx = x 之和，sy = y 之和，sxx = x^2 之和，sxy = x*y 之和，
 * n 为点数；x0/x1 = 加入的第一个和最后一个 x（即跨度）。
 * x 是参考帧索引（步长 20 ms），y 的单位是半音。 */
typedef struct { float sx, sy, sxx, sxy; uint32_t n; float x0, x1; } fit_t;

static void fit_add(fit_t *f, float x, float y)
{
    if (!f->n) f->x0 = x;
    f->x1 = x;
    f->sx += x; f->sy += y; f->sxx += x * x; f->sxy += x * y; f->n++;
}

/* Direction of the fitted line: +1 rises, -1 falls, 0 flat or not enough
 * points (< 5 frames = 100 ms of voiced ending).
 *   slope  = (n*Sxy - Sx*Sy) / (n*Sxx - Sx^2)     (ordinary least squares)
 *   change = slope * (x1 - x0)                    (semitones over the ending)
 * |change| must exceed INTO_END_CHANGE_ST (1.5 st) to count as a rise/fall.
 * 拟合直线的方向：+1 上升，-1 下降，0 表示平或点数不足
 * （< 5 帧 = 句末浊音不足 100 ms）。
 *   slope 为普通最小二乘斜率，change 为句末部分的变化量（半音），公式见上。
 * |change| 必须超过 INTO_END_CHANGE_ST（1.5 st）才算上升/下降。 */
static int8_t fit_direction(const fit_t *f)
{
    if (f->n < 5u) return 0;                                    /* not enough to say / 数据不足，无法判断 */
    float n = (float)f->n, den = n * f->sxx - f->sx * f->sx;
    if (den <= 0.0f) return 0;
    float slope = (n * f->sxy - f->sx * f->sy) / den;           /* semitones per frame / 每帧的半音数 */
    float change = slope * (f->x1 - f->x0);
    return change > INTO_END_CHANGE_ST ? 1 : change < -INTO_END_CHANGE_ST ? -1 : 0;
}

/* Fill the melody fields of *out (see intonation.h for the parameters).
 * Leaves pitch_valid = 0 (and empty contours) when there is too little
 * voiced speech to judge.
 * 填充 *out 中与旋律相关的字段（参数见 intonation.h）。
 * 如果浊音语音太少无法判断，则保持 pitch_valid = 0（曲线为空）。 */
void intonation_analyse(const feat_frame_t *ref, uint32_t nref, uint32_t r0, uint32_t n,
                        const feat_frame_t *user, uint32_t u0, uint32_t m,
                        const uint16_t *uidx, struct cmp_result *out)
{
    out->pitch_valid = 0;
    out->pitch_score = 0;
    out->pitch_dev_st = 0.0f;
    out->end_ref = out->end_user = 0;
    memset(out->melody_ref, (uint8_t)CMP_PITCH_NONE, sizeof out->melody_ref);
    memset(out->melody_user, (uint8_t)CMP_PITCH_NONE, sizeof out->melody_user);
    if (!n || !m) return;

    /* Step 2: each speaker's own reference pitch (median over the speech).
     * 第 2 步：每个说话人各自的基准音高（语音部分的中位数）。 */
    /* The median, not the mean: a few octave errors move the mean a lot but
     * the median hardly at all.
     * 用中位数而不是平均值：少数几个八度错误会让平均值大幅变化，
     * 而中位数几乎不受影响。 */
    uint8_t qr = median_pitch(ref, r0, r0 + n), qu = median_pitch(user, u0, u0 + m);
    if (!qr || !qu) return;                                     /* whispered / no voicing / 耳语或没有浊音 */
    float mr = feat_pitch_semitones(qr), mu = feat_pitch_semitones(qu);

    /* Step 4: walk along the reference; the DTW path gives the user frame
     * spoken at the same moment. Accumulate the deviation and, for the last
     * part of the phrase, two regression lines (reference and user).
     * 第 4 步：沿参考逐帧前进；DTW 路径给出同一时刻说出的用户帧。累加偏差，
     * 并对短语的最后一部分计算两条回归直线（参考和用户）。 */
    /* Details worth knowing:
     *   - "the ending" is the last 35 % of the reference speech region, in
     *     reference time; the user's line uses the same x axis (reference
     *     frame index), mapped through the DTW path;
     *   - the reference line takes every voiced reference frame there, the
     *     user line only frames where BOTH are voiced (the `continue`s);
     *   - the deviation |sr - su| only counts pairs where both are voiced.
     * 值得了解的细节：
     *   - “句末”是参考语音区域按参考时间计的最后 35 %；用户的直线使用同一条
     *     x 轴（参考帧索引），通过 DTW 路径映射；
     *   - 参考直线取该区域内所有浊音参考帧，用户直线只取两者都（BOTH）是
     *     浊音的帧（即那些 `continue`）；
     *   - 偏差 |sr - su| 只统计两者都是浊音的帧对。 */
    float dev_sum = 0.0f;
    uint32_t pairs = 0;
    uint32_t end_from = (uint32_t)((float)n * (1.0f - INTO_END_PART));
    fit_t fr, fu;
    memset(&fr, 0, sizeof fr);
    memset(&fu, 0, sizeof fu);
    for (uint32_t i = 0; i < n; i++) {
        float sr = rel_st(&ref[r0 + i], mr);
        float su = rel_st(&user[uidx[i]], mu);
        if (isnan(sr)) continue;
        if (i >= end_from) fit_add(&fr, (float)i, sr);
        if (isnan(su)) continue;
        if (i >= end_from) fit_add(&fu, (float)i, su);
        dev_sum += fabsf(sr - su);
        pairs++;
    }
    if (pairs < INTO_MIN_PAIRS) return;

    /* Step 5: score and sentence ending.
     * 第 5 步：评分和句末语调。 */
    /* score = 100 * (5 - dev) / (5 - 1): dev 1 st -> 100, 3 st -> 50,
     * 5 st -> 0. A deviation below 1 st gives s > 100; it is capped at 100
     * BEFORE the ending penalty, so a wrong ending always costs the full 25
     * points (otherwise dev 0.5 st + wrong ending would give 88, not 75).
     * score = 100 * (5 - dev) / (5 - 1)：dev 1 st -> 100，3 st -> 50，5 st -> 0。
     * 偏差小于 1 st 时 s > 100；它在句末惩罚之前（BEFORE）就被限制到 100，
     * 所以句末错误总是扣满 25 分（否则 dev 0.5 st + 句末错误会得到 88 而不是 75）。 */
    out->pitch_valid = 1;
    out->pitch_dev_st = dev_sum / (float)pairs;
    float s = 100.0f * (INTO_BAD_DEV_ST - out->pitch_dev_st) / (INTO_BAD_DEV_ST - INTO_GOOD_DEV_ST);
    out->end_ref = fit_direction(&fr);
    out->end_user = fit_direction(&fu);
    if (s > 100.0f) s = 100.0f;                                 /* cap first: see above / 先限幅：见上文 */
    /* The sentence ending carries the most meaning (question or statement),
     * but it is short, so it hardly moves the average deviation. A wrong
     * ending direction therefore costs a fixed penalty on top.
     * 句末语调承载的含义最多（疑问还是陈述），但它很短，几乎不影响平均偏差。
     * 因此句末方向错误要额外扣除一个固定的惩罚分。 */
    /* Only when the original clearly rises or falls; a flat original ending
     * is never penalised.
     * 只有原声句末明显上升或下降时才惩罚；原声句末平调时从不扣分。 */
    if (out->end_ref != 0 && out->end_user != out->end_ref) s -= INTO_END_PENALTY;
    out->pitch_score = (uint8_t)(s < 0.0f ? 0.0f : s > 100.0f ? 100.0f : s + 0.5f);

    /* Contours for the display: the same 64 bins as the word timeline, over
     * the whole reference phrase (the trimmed silence stays empty).
     * 用于显示的曲线：与单词时间轴相同的 64 个分箱，覆盖整个参考短语
     * （被裁掉的静音部分保持为空）。 */
    /* Each bin is the mean of the voiced frames in it, in half-semitones
     * relative to each speaker's median. The user curve is read through
     * uidx[], so it is drawn on the reference time axis and lines up with
     * the original even if the user spoke faster or slower.
     * 每个分箱是其中浊音帧的平均值，单位为半个半音，相对于各自说话人的中位数。
     * 用户曲线通过 uidx[] 读取，因此画在参考时间轴上，即使用户说得更快或更慢，
     * 也能与原声对齐。 */
    for (uint32_t bin = 0; bin < CMP_TIMELINE_BINS; bin++) {
        uint32_t a = (bin * nref) / CMP_TIMELINE_BINS, b = ((bin + 1u) * nref) / CMP_TIMELINE_BINS;
        if (b <= a) b = a + 1u;
        float ar = 0.0f, au = 0.0f;
        uint32_t kr = 0, ku = 0;
        for (uint32_t f = a; f < b && f < nref; f++) {
            if (f < r0 || f >= r0 + n) continue;
            float sr = rel_st(&ref[f], mr), su = rel_st(&user[uidx[f - r0]], mu);
            if (!isnan(sr)) { ar += sr; kr++; }
            if (!isnan(su)) { au += su; ku++; }
        }
        if (kr) out->melody_ref[bin] = to_half_st(ar / (float)kr);
        if (ku) out->melody_user[bin] = to_half_st(au / (float)ku);
    }
}

const char *intonation_dir_name(int8_t dir)
{
    return dir > 0 ? "rises" : dir < 0 ? "falls" : "flat";
}
