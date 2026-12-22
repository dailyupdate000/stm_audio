/* features.c -- log-mel + energy + pitch per 20 ms frame. See features.h. */
/* features.c -- 每 20 ms 一帧的 log-mel + 能量 + 音高。参见 features.h。 */
/*
 * First stage of the practice pipeline:
 *   audio (16 kHz mono) -> feat_push() HERE -> feat_frame_t[] -> vad.c ->
 *   compare.c (DTW on the bands) -> intonation.c (uses the pitch bytes).
 * The reference phrase is analysed while it plays (a tap in the audio
 * engine) and the user's attempt while it is recorded, so no audio is ever
 * stored for the comparison: only these 22-byte frames (~1.1 KB/s).
 * 练习（practice）处理管线的第一级：
 *   音频（16 kHz 单声道）-> 此处的 feat_push() -> feat_frame_t[] -> vad.c ->
 *   compare.c（在各频带上做 DTW）-> intonation.c（使用音高字节）。
 * 参考句在播放时进行分析（音频引擎中的一个分接点），用户的跟读在录音时进行分析，
 * 因此比较时从不存储音频：只存储这些 22 字节的帧（约 1.1 KB/s）。
 *
 * Per frame (400 samples = 25 ms, every 320 samples = 20 ms):
 *   1. frame energy in dBFS (mean square of the raw samples),
 *   2. YIN pitch on the raw samples (needs no window),
 *   3. Hamming window, zero-pad to 512, FFT, power spectrum,
 *   4. 20 triangular mel bands (100..7600 Hz), each converted to dB,
 *   5. all three stored as bytes: q = (dB + 100) * 2 (0.5 dB per step).
 * 每一帧（400 个采样 = 25 ms，每隔 320 个采样 = 20 ms 一帧）：
 *   1. 以 dBFS 表示的帧能量（原始采样的均方值），
 *   2. 在原始采样上计算 YIN 音高（不需要加窗），
 *   3. 加 Hamming 窗，补零到 512，FFT，功率谱，
 *   4. 20 个三角形 mel 频带（100..7600 Hz），每个都转换为 dB，
 *   5. 三者都以字节存储：q = (dB + 100) * 2（每级 0.5 dB）。
 *
 * Memory: FFT tables + Hamming window in CCM (~3.6 KB), the 512-point re/im
 * work arrays in SRAM (4 KB). Everything is static; there is one extractor,
 * so feat_frame() is not re-entrant (do not call it from two contexts).
 * 内存：FFT 表 + Hamming 窗放在 CCM 中（约 3.6 KB），512 点的 re/im 工作数组
 * 放在 SRAM 中（4 KB）。全部为静态分配；只有一个提取器，因此 feat_frame()
 * 不可重入（不要在两个上下文中调用它）。
 */
#include "features.h"
#include "fft.h"
#include <math.h>
#include <string.h>

static AB_CCM fft_t  s_fft;
static AB_CCM float  s_hamming[FEAT_WIN];
static float         s_re[FEAT_FFT], s_im[FEAT_FFT];   /* SRAM: CCM budget is used by the stack.
                                                         * s_im doubles as YIN scratch (d'(tau))
                                                         * before the FFT needs it.
                                                         * SRAM：CCM 的空间预算已被栈占用。
                                                         * 在 FFT 用到 s_im 之前，它兼作 YIN 的
                                                         * 临时缓冲区（d'(tau)）。 */
static uint16_t      s_edge[FEAT_BANDS + 2u];      /* FFT bin of each mel edge / 每个 mel 边界对应的 FFT 频点 */
static int           s_ready;

/* Standard (HTK-style) mel scale: roughly linear below 1 kHz, logarithmic
 * above, like the ear's frequency resolution.
 * 标准（HTK 风格）mel 刻度：1 kHz 以下近似线性，以上为对数，
 * 与人耳的频率分辨率相似。 */
static float hz_to_mel(float hz) { return 2595.0f * log10f(1.0f + hz / 700.0f); }
static float mel_to_hz(float m)  { return 700.0f * (powf(10.0f, m / 2595.0f) - 1.0f); }

/*
 * Build the tables: FFT twiddles, Hamming window and the mel band edges.
 * Called once at boot, and lazily by feat_frame()/feat_init() if forgotten.
 * 建立各种表：FFT 旋转因子、Hamming 窗和 mel 频带边界。
 * 启动时调用一次；如果忘了调用，feat_frame()/feat_init() 会延迟调用它。
 *
 * Mel edges: 20 triangular bands need 22 edge points, spaced evenly in mel
 * between 100 Hz and 7600 Hz (about 126 mel apart). Band b rises from
 * edge b to edge b+1 and falls to edge b+2, so neighbouring triangles
 * overlap by half. Each edge is rounded to the nearest FFT bin
 * (16000 / 512 = 31.25 Hz per bin).
 * mel 边界：20 个三角形频带需要 22 个边界点，在 100 Hz 到 7600 Hz 之间按 mel
 * 均匀分布（间隔约 126 mel）。频带 b 从边界 b 上升到边界 b+1，再下降到边界 b+2，
 * 因此相邻三角形重叠一半。每个边界都取整到最近的 FFT 频点
 * （每个频点 16000 / 512 = 31.25 Hz）。
 */
void feat_global_init(void)
{
    fft_init(&s_fft, FEAT_FFT);
    /* Hamming window: 0.54 - 0.46 cos(2 pi n / (N-1)). Lower side lobes than
     * a rectangle, so a strong low formant does not leak into higher bands.
     * Hamming 窗：0.54 - 0.46 cos(2 pi n / (N-1))。旁瓣比矩形窗低，
     * 因此较强的低频共振峰不会泄漏到更高的频带中。 */
    for (uint32_t n = 0; n < FEAT_WIN; n++)
        s_hamming[n] = 0.54f - 0.46f * cosf(2.0f * 3.14159265f * (float)n / (float)(FEAT_WIN - 1u));

    /* 100 Hz: below that there is mostly hum and the voice fundamental, not
     * the formants. 7600 Hz: just under Nyquist (8 kHz) of 16 kHz audio.
     * 100 Hz：低于此频率的主要是工频嗡声和嗓音基频，而不是共振峰。
     * 7600 Hz：略低于 16 kHz 音频的奈奎斯特频率（8 kHz）。 */
    float m0 = hz_to_mel(100.0f), m1 = hz_to_mel(7600.0f);
    for (uint32_t i = 0; i < FEAT_BANDS + 2u; i++) {
        float hz = mel_to_hz(m0 + (m1 - m0) * (float)i / (float)(FEAT_BANDS + 1u));
        uint32_t bin = (uint32_t)(hz * (float)FEAT_FFT / (float)FEAT_FS + 0.5f);
        if (i && bin <= s_edge[i - 1u]) bin = s_edge[i - 1u] + 1u;   /* keep bands >= 1 bin wide / 保持频带宽度 >= 1 个频点 */
        s_edge[i] = (uint16_t)bin;
    }
    s_ready = 1;
}

/* dB -> stored byte, (dB + 100) * 2 rounded, clamped to 0..255.
 * So 0 = -100 dB (or quieter) and 255 = +27.5 dB.
 * dB -> 存储字节：(dB + 100) * 2 四舍五入，限制在 0..255。
 * 因此 0 = -100 dB（或更安静），255 = +27.5 dB。 */
static uint8_t db_to_q(float db)
{
    int q = FEAT_DB_TO_Q(db);
    return (uint8_t)AB_CLAMP(q, 0, 255);
}

/* ---------------------------------------------------------------- pitch --
 * YIN pitch estimator on one 25 ms frame (400 samples at 16 kHz).
 * 在一个 25 ms 帧（16 kHz 下 400 个采样）上运行的 YIN 音高估计器。
 *
 *  1. Difference function   d(tau) = mean over j of (x[j] - x[j+tau])^2
 *     A periodic signal repeats after one period T, so d(T) is close to 0.
 *     (Plain autocorrelation would also peak at 2T, 3T...; the difference
 *     form plus step 2 makes the first true period stand out.)
 *     The mean runs over the 400 - tau samples that exist, so long lags
 *     are not penalised for having fewer terms.
 *     差分函数 d(tau) = 对 j 求 (x[j] - x[j+tau])^2 的平均值。
 *     周期信号在一个周期 T 之后重复，因此 d(T) 接近 0。
 *     （普通自相关在 2T、3T... 处也会出现峰值；差分形式加上第 2 步
 *     能让第一个真正的周期凸显出来。）
 *     平均值是对实际存在的 400 - tau 个采样求取的，因此较长的延迟不会因
 *     项数较少而吃亏。
 *  2. Cumulative mean normalisation
 *        d'(tau) = d(tau) / ((1/tau) * sum_{k=1..tau} d(k)),   d'(0) = 1
 *     d' is ~1 for noise and dips towards 0 at the period. This removes the
 *     dependence on loudness and suppresses the trivial dip at tau = 0.
 *     累积均值归一化（公式见上）。对噪声而言 d' 约为 1，在周期处下凹趋向 0。
 *     这消除了对响度的依赖，并抑制了 tau = 0 处的平凡凹点。
 *  3. Absolute threshold: take the FIRST tau (shortest period) where d' falls
 *     below 0.15 and follow the dip to its minimum. Taking the first dip,
 *     not the global minimum, avoids "octave too low" errors.
 *     绝对阈值：取 d' 低于 0.15 的第一个（FIRST）tau（最短周期），并沿该凹陷
 *     找到其最小值。取第一个凹陷而不是全局最小值，可以避免“低一个八度”的错误。
 *  4. Parabolic interpolation around the minimum gives a sub-sample period,
 *     so the result is not quantised to 16 kHz / tau.
 *     在最小值附近做抛物线插值，得到亚采样精度的周期，因此结果不会被量化为
 *     16 kHz / tau。
 *  5. Unvoiced (s, t, breath, silence): no dip below the threshold, or the
 *     frame is too quiet -> FEAT_PITCH_NONE.
 *     清音（s、t、呼吸声、静音）：没有低于阈值的凹陷，或者该帧太安静
 *     -> FEAT_PITCH_NONE。
 *
 * Cost: sum over tau = 1..229 of (400 - tau) = ~65 k multiply-adds per
 * frame, ~3.3 M/s at 50 frames/s: well within
 * the Cortex-M4F budget while practising (the player runs at 16 kHz mono then).
 * 开销：对 tau = 1..229 求 (400 - tau) 之和 = 每帧约 65 k 次乘加，
 * 在 50 帧/秒时约 3.3 M/s：练习时完全在 Cortex-M4F 的预算之内
 * （此时播放器以 16 kHz 单声道运行）。
 */
/* HINT: YIN_THRESHOLD trades voiced coverage against octave errors. Raise it
 * (0.20) if quiet or breathy endings come out unvoiced and the melody check
 * says "not measured"; lower it (0.10, the paper's value) if the contour
 * shows octave jumps. Check with tests/host test_pitch after any change.
 * 提示：YIN_THRESHOLD 在浊音覆盖率和八度错误之间权衡。若轻声或带气声的句尾
 * 被判为清音、旋律检查显示 "not measured"，就调高它（0.20）；若音高曲线出现
 * 八度跳变，就调低它（0.10，论文中的取值）。任何修改之后都要用 tests/host
 * 中的 test_pitch 检查。 */
#define YIN_THRESHOLD   0.15f
#define YIN_MIN_DB      (-50.0f)        /* quieter frames are not analysed / 更安静的帧不做分析 */

/* Pitch byte -> Hz. q = 1 is 50 Hz, each step is 1/4 semitone, so
 * f = 50 * 2^((q-1) / 48). Example: q = 49 -> 100 Hz, q = 97 -> 200 Hz.
 * 音高字节 -> Hz。q = 1 为 50 Hz，每级为 1/4 半音，因此
 * f = 50 * 2^((q-1) / 48)。例如：q = 49 -> 100 Hz，q = 97 -> 200 Hz。 */
float feat_pitch_hz(uint8_t q)
{
    if (q == FEAT_PITCH_NONE) return 0.0f;
    return FEAT_PITCH_REF_HZ * powf(2.0f, ((float)q - 1.0f) / (12.0f * FEAT_PITCH_STEPS));
}

/* Pitch byte -> semitones above 50 Hz (only differences matter downstream).
 * Do not call it with FEAT_PITCH_NONE: that would give -0.25, not "none".
 * 音高字节 -> 高于 50 Hz 的半音数（下游只关心差值）。
 * 不要用 FEAT_PITCH_NONE 调用它：那会得到 -0.25，而不是“无”。 */
float feat_pitch_semitones(uint8_t q)
{
    return ((float)q - 1.0f) / FEAT_PITCH_STEPS;
}

/* Hz -> pitch byte, rounded to the nearest quarter semitone, clamped to
 * 1..255 (50 Hz .. ~1.2 kHz). 0 Hz or less -> FEAT_PITCH_NONE.
 * Hz -> 音高字节，取整到最近的四分之一半音，限制在 1..255
 * （50 Hz .. 约 1.2 kHz）。0 Hz 或更低 -> FEAT_PITCH_NONE。 */
uint8_t feat_pitch_quantise(float hz)
{
    if (hz <= 0.0f) return FEAT_PITCH_NONE;
    float q = 1.0f + 12.0f * FEAT_PITCH_STEPS * log2f(hz / FEAT_PITCH_REF_HZ) + 0.5f;
    return (uint8_t)AB_CLAMP(q, 1.0f, 255.0f);
}

/* YIN on the 400 raw samples x[]. frame_db: frame level in dBFS (gate).
 * Returns the quantised pitch byte, or FEAT_PITCH_NONE. Side effect: uses
 * s_im[0..229] as scratch for d'(tau), so the caller must clear s_im after.
 * 在 400 个原始采样 x[] 上运行 YIN。frame_db：以 dBFS 表示的帧电平（门限）。
 * 返回量化后的音高字节，或 FEAT_PITCH_NONE。副作用：使用 s_im[0..229] 作为
 * d'(tau) 的临时缓冲区，因此调用者之后必须清零 s_im。 */
static uint8_t yin_pitch(const int16_t *x, float frame_db)
{
    /* Lag range: a period of tau samples means f0 = 16000 / tau Hz. */
    /* 延迟范围：周期为 tau 个采样意味着 f0 = 16000 / tau Hz。 */
    const uint32_t tau_min = (uint32_t)((float)FEAT_FS / FEAT_PITCH_MAX_HZ);         /* 40  */
    const uint32_t tau_max = (uint32_t)((float)FEAT_FS / FEAT_PITCH_MIN_HZ) + 1u;    /* 229 */
    float *dn = s_im;                                   /* d'(tau), tau = 0..tau_max */

    if (frame_db < YIN_MIN_DB) return FEAT_PITCH_NONE;

    /* steps 1 + 2 */
    /* 第 1 + 2 步 */
    /* d'(tau) = d(tau) * tau / sum_{k=1..tau} d(k): `running` is that sum.
     * All lags from 1 are needed (not just tau_min..) because the cumulative
     * mean includes the small lags. Works on int16 values directly; the
     * scale cancels in the ratio.
     * d'(tau) = d(tau) * tau / sum_{k=1..tau} d(k)：`running` 就是这个和。
     * 需要从 1 开始的所有延迟（而不仅是 tau_min..），因为累积均值包含了较小的
     * 延迟。直接在 int16 值上计算；比例因子在比值中相互抵消。 */
    float running = 0.0f;
    dn[0] = 1.0f;
    for (uint32_t tau = 1; tau <= tau_max; tau++) {
        uint32_t n = FEAT_WIN - tau;
        float acc = 0.0f;
        for (uint32_t j = 0; j < n; j++) {
            float d = (float)(x[j] - x[j + tau]);
            acc += d * d;
        }
        float d = acc / (float)n;
        running += d;
        dn[tau] = running > 0.0f ? d * (float)tau / running : 1.0f;
    }

    /* step 3: first dip below the threshold, then walk down to its bottom */
    /* 第 3 步：找到第一个低于阈值的凹陷，然后沿它走到谷底 */
    /* The search stops at tau_max - 1, so dn[best + 1] below always exists. */
    /* 搜索在 tau_max - 1 处停止，因此下面的 dn[best + 1] 总是存在。 */
    uint32_t best = 0;
    for (uint32_t tau = tau_min; tau < tau_max; tau++) {
        if (dn[tau] < YIN_THRESHOLD) {
            while (tau + 1u < tau_max && dn[tau + 1u] < dn[tau]) tau++;
            best = tau;
            break;
        }
    }
    if (!best) return FEAT_PITCH_NONE;                  /* step 5: unvoiced / 第 5 步：清音 */

    /* step 4: parabola through (best-1, best, best+1) */
    /* 第 4 步：过 (best-1, best, best+1) 三点的抛物线 */
    /* Vertex of the parabola through three equally spaced points:
     *   shift = (a - c) / (2 (a - 2b + c)), in samples, |shift| <= 1.
     * den <= 0 would mean b is not a local minimum: use no shift.
     * 过三个等间距点的抛物线的顶点：
     *   shift = (a - c) / (2 (a - 2b + c))，以采样为单位，|shift| <= 1。
     * den <= 0 意味着 b 不是局部最小值：此时不做偏移。 */
    float a = dn[best - 1u], b = dn[best], c = dn[best + 1u];
    float den = a - 2.0f * b + c;
    float shift = den > 1e-9f ? 0.5f * (a - c) / den : 0.0f;
    shift = AB_CLAMP(shift, -1.0f, 1.0f);
    return feat_pitch_quantise((float)FEAT_FS / ((float)best + shift));
}

/* ---------------------------------------------------------------- frame -- */
/*
 * Compute one feature frame from FEAT_WIN (400) int16 samples at 16 kHz.
 * out->energy: frame level, out->band[]: 20 log-mel values (both 0.5 dB
 * steps, q = (dB + 100) * 2), out->pitch: YIN pitch byte.
 * Uses the static s_re / s_im buffers (not re-entrant).
 * 由 16 kHz 下的 FEAT_WIN（400）个 int16 采样计算一个特征帧。
 * out->energy：帧电平；out->band[]：20 个 log-mel 值（两者都以 0.5 dB 为一级，
 * q = (dB + 100) * 2）；out->pitch：YIN 音高字节。
 * 使用静态的 s_re / s_im 缓冲区（不可重入）。
 */
void feat_frame(const int16_t *x, feat_frame_t *out)
{
    if (!s_ready) feat_global_init();

    /* Energy of the raw (unwindowed) samples, scaled to +-1.0 full scale,
     * and the windowed copy for the FFT in the same pass.
     * 在同一遍循环中计算原始（未加窗）采样的能量（缩放到满量程 +-1.0），
     * 并生成供 FFT 使用的加窗副本。 */
    float e = 0.0f;
    for (uint32_t n = 0; n < FEAT_WIN; n++) {
        float v = (float)x[n] * (1.0f / 32768.0f);
        e += v * v;
        s_re[n] = v * s_hamming[n];
        s_im[n] = 0.0f;
    }
    /* Zero-pad 400 -> 512 samples (the FFT needs a power of two). */
    /* 补零 400 -> 512 个采样（FFT 需要 2 的幂）。 */
    for (uint32_t n = FEAT_WIN; n < FEAT_FFT; n++) { s_re[n] = 0.0f; s_im[n] = 0.0f; }
    /* Mean square in dBFS: a full-scale sine gives about -3 dB, silence
     * -100 dB (the 1e-10 avoids log10(0)).
     * 以 dBFS 表示的均方值：满量程正弦波约为 -3 dB，静音为 -100 dB
     * （1e-10 用于避免 log10(0)）。 */
    float frame_db = 10.0f * log10f(e / (float)FEAT_WIN + 1e-10f);
    out->energy = db_to_q(frame_db);
    out->pitch = yin_pitch(x, frame_db);                /* uses s_im as scratch ... / 把 s_im 用作临时缓冲区…… */
    for (uint32_t n = 0; n < FEAT_FFT; n++) s_im[n] = 0.0f;   /* ... so clear it again / ……所以再次清零 */

    fft_run(&s_fft, s_re, s_im);
    /* Real input: bins 0..256 (DC .. Nyquist) hold all the information. */
    /* 实数输入：频点 0..256（直流 .. 奈奎斯特）包含了全部信息。 */
    for (uint32_t k = 0; k <= FEAT_FFT / 2u; k++)          /* power spectrum in s_re / 功率谱存放在 s_re 中 */
        s_re[k] = s_re[k] * s_re[k] + s_im[k] * s_im[k];

    /* Triangular mel filter: weight rises 0 -> 1 from edge lo to mid and
     * falls 1 -> 0 from mid to hi. The weighted power sum is the band energy.
     * 三角形 mel 滤波器：权重从边界 lo 到 mid 由 0 升到 1，从 mid 到 hi 由 1 降到 0。
     * 加权后的功率和即为该频带的能量。 */
    for (uint32_t b = 0; b < FEAT_BANDS; b++) {
        uint32_t lo = s_edge[b], mid = s_edge[b + 1u], hi = s_edge[b + 2u];
        float acc = 0.0f;
        for (uint32_t k = lo; k < hi && k <= FEAT_FFT / 2u; k++) {
            float w = k < mid ? (float)(k - lo) / (float)(mid - lo)
                              : (float)(hi - k) / (float)(hi - mid);
            acc += w * s_re[k];
        }
        /* normalise so a full-scale sine lands near 0 dB */
        /* 归一化，使满量程正弦波落在 0 dB 附近 */
        /* (N/2)^2 = N^2/4 is |X|^2 of an unwindowed full-scale sine of N
         * samples at its own bin; the Hamming window and the triangle
         * weights move the real value by a few dB. Only differences between
         * frames and speakers matter later (compare.c subtracts band means),
         * so the absolute offset is harmless.
         * (N/2)^2 = N^2/4 是 N 个采样的未加窗满量程正弦波在其自身频点处的 |X|^2；
         * Hamming 窗和三角形权重会使实际值偏移几个 dB。后续只关心帧与帧之间、
         * 说话人与说话人之间的差值（compare.c 会减去频带均值），
         * 因此绝对偏移无害。 */
        out->band[b] = db_to_q(10.0f * log10f(acc / (float)(FEAT_WIN * FEAT_WIN / 4u) + 1e-10f));
    }
}

/* Start a new feature stream writing into storage[0..cap-1] (e.g. s_ref for
 * the reference, s_user for the attempt).
 * 开始一个新的特征流，写入 storage[0..cap-1]（例如参考句用 s_ref，
 * 用户跟读用 s_user）。 */
void feat_init(feat_stream_t *fs, feat_frame_t *storage, uint32_t cap)
{
    if (!s_ready) feat_global_init();
    fs->frames = storage;
    fs->cap = cap;
    fs->count = 0;
    fs->pend_len = 0;
    fs->dropped = 0;
}

/*
 * Feed n samples (any block size). Every time 400 samples are pending, one
 * frame is computed, then the window slides by 320 samples (the last 80
 * samples stay as the overlap with the next frame). Frames beyond `cap` are
 * counted in fs->dropped instead of stored: the phrase was longer than the
 * buffer (12 s reference / 17 s attempt).
 * Cost: one feat_frame() (FFT + YIN) per 20 ms of audio, so call it from the
 * main loop, not from an interrupt.
 * 送入 n 个采样（任意块大小）。每当累积满 400 个待处理采样，就计算一帧，
 * 然后窗口滑动 320 个采样（最后 80 个采样保留，作为与下一帧的重叠部分）。
 * 超出 `cap` 的帧不再存储，而是计入 fs->dropped：说明该句比缓冲区更长
 * （参考句 12 s / 跟读 17 s）。
 * 开销：每 20 ms 音频调用一次 feat_frame()（FFT + YIN），因此应在主循环中
 * 调用，而不是在中断中调用。
 */
void feat_push(feat_stream_t *fs, const int16_t *x, uint32_t n)
{
    while (n) {
        uint32_t take = AB_MIN(n, FEAT_WIN - fs->pend_len);
        memcpy(&fs->pend[fs->pend_len], x, take * sizeof(int16_t));
        fs->pend_len += take;
        x += take;
        n -= take;
        if (fs->pend_len == FEAT_WIN) {
            if (fs->count < fs->cap) feat_frame(fs->pend, &fs->frames[fs->count++]);
            else fs->dropped++;
            /* slide by one hop */
            /* 滑动一个帧移（hop） */
            memmove(fs->pend, &fs->pend[FEAT_HOP], (FEAT_WIN - FEAT_HOP) * sizeof(int16_t));
            fs->pend_len = FEAT_WIN - FEAT_HOP;
        }
    }
}
