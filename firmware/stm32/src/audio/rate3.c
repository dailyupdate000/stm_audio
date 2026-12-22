/* rate3.c -- see rate3.h. Polyphase FIR interpolator and decimator, factor 3. */
/* rate3.c —— 参见 rate3.h。因子为 3 的多相（polyphase）FIR 插值器和抽取器。 */
/*
 * Runs INSIDE the I2S DMA interrupts (audio_engine.c: i2s_tx_fill uses up3,
 * i2s_rx_data uses down3), only on the Bluetooth route when the engine runs
 * at 16 kHz and the module's I2S at 48 kHz. So: fixed-point only, no
 * allocation, bounded time per call (one DMA half-buffer: 240 frames at
 * 48 kHz = 80 frames at 16 kHz). Design, response and test numbers:
 * docs/algorithms.md section 2.1.
 * 在 I2S DMA 中断内部运行（audio_engine.c：i2s_tx_fill 使用 up3，
 * i2s_rx_data 使用 down3），仅用于蓝牙通路：此时音频引擎以 16 kHz 运行，
 * 而模块的 I2S 为 48 kHz。因此：只用定点运算，不分配内存，每次调用的耗时
 * 有上限（一个 DMA 半缓冲区：48 kHz 下 240 帧 = 16 kHz 下 80 帧）。设计、
 * 频率响应和测试数据见 docs/algorithms.md 第 2.1 节。
 *
 * Fixed point: coefficients are Q15 (32768 = 1.0) with an overall gain of 3.
 * Why gain 3: interpolating by 3 is "insert two zeros after every sample, then
 * low-pass"; the zeros lower the level by 3, so the filter puts it back. Each
 * polyphase branch (h[p], h[p+3], h[p+6], ...) sums to exactly 32768, so a DC
 * input comes out unchanged in every output phase (no 16 kHz ripple).
 * The decimator uses the same filter and divides by 3 * 32768.
 * 定点格式：系数为 Q15（32768 = 1.0），总增益为 3。
 * 为什么增益是 3：3 倍插值就是"在每个采样后插入两个零，然后低通滤波"；
 * 插入的零使电平降为 1/3，所以由滤波器补回来。每个多相分支（h[p]、
 * h[p+3]、h[p+6]……）之和恰好为 32768，因此直流输入在每个输出相位上都
 * 原样输出（没有 16 kHz 纹波）。
 * 抽取器使用同一个滤波器，并除以 3 * 32768。
 *
 * History rings are "doubled": each new sample is written at pos AND at
 * pos + length, so the newest-first window x[0..len) starting at pos is
 * always contiguous in memory and the inner loop needs no wrap check.
 * 历史环形缓冲区是"双倍"的：每个新采样同时写到 pos 和 pos + length，
 * 因此从 pos 开始、最新采样在前的窗口 x[0..len) 在内存中总是连续的，
 * 内层循环无需检查回绕。
 *
 * HINT: if the Bluetooth headset sounds muffled in practice mode, that is
 *       mostly the HFP link (CVSD: 4 kHz, mSBC: 8 kHz), not this filter, which
 *       is flat to 3.4 kHz and -1.3 dB at 6 kHz.
 * 提示：如果练习模式下蓝牙耳机听起来发闷，原因主要在 HFP 链路（CVSD：
 *       4 kHz，mSBC：8 kHz），而不是本滤波器；本滤波器到 3.4 kHz 都是平坦的，
 *       在 6 kHz 处为 -1.3 dB。
 * HINT: to redesign the filter, rerun the numpy lines below, keep 48 taps
 *       (RATE3_TAPS must stay a multiple of 3) and re-fix each phase sum to
 *       32768; then run test_rate3 on the PC.
 * 提示：要重新设计滤波器，请重新运行下面的 numpy 语句，保持 48 个抽头
 *       （RATE3_TAPS 必须保持为 3 的倍数），并把每个相位的系数和重新修正为
 *       32768；然后在电脑上运行 test_rate3。
 */
#include "rate3.h"
#include "platform.h"
#include <string.h>

/* numpy: n = arange(48) - 23.5; h = 2*fc/fs * sinc(2*fc/fs*n) * kaiser(48, 8);
 * fc = 7000, fs = 48000; h /= sum(h); q = round(h * 3 * 32768), then each of
 * the three phases (q[p::3]) corrected to sum to exactly 32768.
 * numpy 计算方法如上；然后把三个相位（q[p::3]）各自修正为和恰好等于 32768。 */
/* Symmetric (linear phase): group delay 23.5 samples at 48 kHz = 0.49 ms. */
/* 对称（线性相位）：群延迟为 48 kHz 下 23.5 个采样 = 0.49 ms。 */
const int16_t rate3_coef[RATE3_TAPS] = {
        1,     9,    15,    -2,   -53,   -96,   -50,   126,   321,   293,  -118,  -719,
     -942,  -265,  1149,  2216,  1569, -1156, -4378, -5035,  -538,  9019, 20151, 27635,
    27635, 20151,  9019,  -538, -5035, -4378, -1156,  1569,  2216,  1149,  -265,  -942,
     -719,  -118,   293,   321,   126,   -50,   -96,   -53,    -2,    15,     9,     1,
};

/* Zero history = silence before the first sample. Call with IRQs off if the
 * interrupt could be using the state (audio_engine.c reconfigure() does).
 * 历史清零 = 第一个采样之前是静音。如果中断可能正在使用该状态，调用时要
 * 关中断（audio_engine.c 的 reconfigure() 就是这么做的）。 */
void up3_init(up3_t *u) { memset(u, 0, sizeof *u); }

/* y[3m + p] = sum_k h[3k + p] * x[m - k],  k = 0..15 */
/*
 * in: n stereo frames at 16 kHz; out: 3n stereo frames at 48 kHz.
 * Polyphase: instead of filtering the zero-stuffed 48 kHz signal (2/3 of the
 * products would be "times zero"), each output phase p uses only its 16 taps
 * h[p], h[p+3], ... against the last 16 real input samples.
 * Cost: 16 MACs per output sample and channel.
 * 输入：16 kHz 下 n 个立体声帧；输出：48 kHz 下 3n 个立体声帧。
 * 多相：不对插零后的 48 kHz 信号做滤波（那样 2/3 的乘法都是"乘以零"），
 * 而是让每个输出相位 p 只用自己的 16 个抽头 h[p]、h[p+3]……与最近 16 个
 * 真实输入采样相乘。
 * 开销：每个输出采样、每个声道 16 次乘累加（MAC）。
 */
void up3_run(up3_t *u, const int16_t *in, uint32_t n, int16_t *out)
{
    for (uint32_t m = 0; m < n; m++) {
        /* step pos backwards, so x[0] = newest, x[k] = k samples older */
        /* pos 向后退一步，使 x[0] = 最新采样，x[k] = 早 k 个采样的值 */
        u->pos = (u->pos == 0u ? RATE3_PHASE : u->pos) - 1u;      /* newest sample first / 最新采样在前 */
        for (uint32_t c = 0; c < 2u; c++) {
            u->hist[c][u->pos] = u->hist[c][u->pos + RATE3_PHASE] = in[2u * m + c];
        }
        for (uint32_t p = 0; p < 3u; p++) {
            for (uint32_t c = 0; c < 2u; c++) {
                const int16_t *x = &u->hist[c][u->pos];
                /* Headroom: |x| <= 32768 and the sum of |h| over one phase is
                 * about 55k, so int32 cannot overflow.
                 * 余量：|x| <= 32768，且一个相位上 |h| 之和约为 55k，所以 int32
                 * 不会溢出。 */
                int32_t acc = 0;                    /* |acc| <= 32768 * 55k < 2^31 */
                for (uint32_t k = 0; k < RATE3_PHASE; k++) acc += (int32_t)rate3_coef[3u * k + p] * x[k];
                /* Q15 -> int16 with round-to-nearest (+0.5 LSB, then >> 15) */
                /* Q15 -> int16，四舍五入（先加 0.5 LSB，再 >> 15） */
                out[2u * (3u * m + p) + c] = ab_sat16((acc + 16384) >> 15);
            }
        }
    }
}

void down3_init(down3_t *d) { memset(d, 0, sizeof *d); }

/* y[m] = (1/3) sum_j h[j] * x[3m - j],  j = 0..47 */
/*
 * in: n stereo frames at 48 kHz, only the LEFT slot is used (the module puts
 * the headset mic there); out: mono 16 kHz. Every input goes into the
 * history, but the 48-tap filter is evaluated only on every 3rd input (the
 * outputs that are kept), so the cost is 16 MACs per input sample. d->phase
 * carries across calls, so n need not be a multiple of 3.
 * 输入：48 kHz 下 n 个立体声帧，只使用左声道时隙（模块把耳机麦克风放在
 * 那里）；输出：16 kHz 单声道。每个输入都进入历史缓冲区，但 48 抽头滤波器
 * 只在每第 3 个输入时计算（即保留下来的输出），因此开销为每个输入采样
 * 16 次 MAC。d->phase 在多次调用之间保持，所以 n 不必是 3 的倍数。
 */
uint32_t down3_run(down3_t *d, const int16_t *in, uint32_t n, int16_t *out)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        d->pos = (d->pos == 0u ? RATE3_TAPS : d->pos) - 1u;
        d->hist[d->pos] = d->hist[d->pos + RATE3_TAPS] = in[2u * i];   /* left slot / 左声道时隙 */
        if (++d->phase < 3u) continue;
        d->phase = 0;
        const int16_t *x = &d->hist[d->pos];
        /* int64: all 48 taps together sum |h| to about 3 x 55k, which with
         * full-scale input can exceed 2^31.
         * 使用 int64：全部 48 个抽头的 |h| 之和约为 3 x 55k，满幅输入时可能
         * 超过 2^31。 */
        int64_t acc = 0;
        for (uint32_t j = 0; j < RATE3_TAPS; j++) acc += (int32_t)rate3_coef[j] * x[j];
        /* undo the gain of 3 and the Q15 scale; C division truncates toward
         * zero (no rounding), an error below 1 LSB
         * 抵消 3 倍增益和 Q15 缩放；C 的除法向零截断（不做舍入），误差小于
         * 1 LSB */
        out[o++] = ab_sat16((int32_t)(acc / 98304));                /* 3 * 32768 */
    }
    return o;
}
