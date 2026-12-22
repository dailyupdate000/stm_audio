/* fft.c -- iterative Cooley-Tukey radix-2 DIT FFT. */
/* fft.c —— 迭代式 Cooley-Tukey 基 2 按时间抽取（DIT）FFT。 */
/*
 * Used by features.c: one 512-point FFT per 20 ms feature frame (the 400
 * windowed samples, zero-padded to 512) to get the power spectrum for the
 * mel bands. The input is real, but this is a plain complex FFT: the caller
 * puts the samples in re[] and zeros in im[]. Simple, and fast enough here
 * (512-point, ~2300 butterflies per frame).
 * 由 features.c 使用：每个 20 ms 特征帧做一次 512 点 FFT（400 个
 * 加窗样本，补零到 512），得到用于 mel 频带的功率谱。输入是实数，
 * 但这里是普通的复数 FFT：调用者把样本放入 re[]，把 0 放入 im[]。
 * 实现简单，速度在这里也足够（512 点，每帧约 2300 次蝶形运算）。
 *
 * Memory: fft_t holds n/2 cosine and n/2 sine values (2 x 256 floats = 2 KB
 * for FFT_MAX_N = 512). The data arrays belong to the caller.
 * 内存：fft_t 保存 n/2 个余弦值和 n/2 个正弦值（FFT_MAX_N = 512 时为
 * 2 x 256 个 float = 2 KB）。数据数组由调用者提供。
 *
 * Convention: forward transform, X[k] = sum_t x[t] * exp(-2*pi*i*k*t/n), no
 * scaling. Output in natural order (bins 0..n-1; for real input bins
 * n/2+1..n-1 are the mirror images of 1..n/2-1).
 * 约定：正变换，X[k] = sum_t x[t] * exp(-2*pi*i*k*t/n)，不做缩放。
 * 输出为自然顺序（频点 0..n-1；对于实数输入，频点 n/2+1..n-1 是
 * 1..n/2-1 的镜像）。
 */
#include "fft.h"
#include <math.h>

/* Prepare twiddle tables for size n (power of two, 2..FFT_MAX_N).
 * Stores W^k = exp(-2*pi*i*k/n) = cos(a) + i*sin(a), a = -2*pi*k/n, for
 * k = 0 .. n/2-1 (a butterfly never needs more). Returns -1 for a bad n.
 * 为长度 n（2 的幂，2..FFT_MAX_N）准备旋转因子表。
 * 存储 W^k = exp(-2*pi*i*k/n) = cos(a) + i*sin(a)，a = -2*pi*k/n，
 * k = 0 .. n/2-1（蝶形运算不会用到更多）。n 不合法时返回 -1。 */
int fft_init(fft_t *f, uint32_t n)
{
    /* (n & (n - 1)) is non-zero unless n is a power of two */
    /* 除非 n 是 2 的幂，否则 (n & (n - 1)) 不为 0 */
    if (n < 2u || n > FFT_MAX_N || (n & (n - 1u))) return -1;
    f->n = n;
    f->log2n = 0;
    while ((1u << f->log2n) < n) f->log2n++;
    for (uint32_t k = 0; k < n / 2u; k++) {
        float a = -2.0f * 3.14159265358979f * (float)k / (float)n;
        f->cos_t[k] = cosf(a);
        f->sin_t[k] = sinf(a);
    }
    return 0;
}

/* Reverse the lowest `bits` bits of x (e.g. bits = 3: 001 -> 100). */
/* 反转 x 的最低 `bits` 位（例如 bits = 3：001 -> 100）。 */
static uint32_t bit_reverse(uint32_t x, uint32_t bits)
{
    uint32_t r = 0;
    for (uint32_t i = 0; i < bits; i++) { r = (r << 1) | (x & 1u); x >>= 1; }
    return r;
}

/* In-place forward FFT of re[0..n-1] + i*im[0..n-1]. */
/* 对 re[0..n-1] + i*im[0..n-1] 做原地正向 FFT。 */
void fft_run(const fft_t *f, float *re, float *im)
{
    uint32_t n = f->n;
    /* Step 1: decimation-in-time needs the input in bit-reversed order.
     * Swap each pair once (only when j > i, otherwise it would swap back).
     * 第 1 步：按时间抽取要求输入按位反转顺序排列。
     * 每对元素只交换一次（仅当 j > i 时交换，否则会被换回去）。 */
    for (uint32_t i = 0; i < n; i++) {
        uint32_t j = bit_reverse(i, f->log2n);
        if (j > i) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    /* Step 2: log2(n) stages. Stage `size` merges pairs of DFTs of length
     * size/2 into DFTs of length `size`. The twiddle for this stage is
     * exp(-2*pi*i*k/size) = table entry k * (n / size) (tstep).
     * 第 2 步：共 log2(n) 级。第 `size` 级把成对的长度为 size/2 的 DFT
     * 合并为长度为 `size` 的 DFT。这一级的旋转因子为
     * exp(-2*pi*i*k/size) = 表中第 k * (n / size) 项（tstep）。 */
    for (uint32_t size = 2; size <= n; size <<= 1) {
        uint32_t half = size >> 1, tstep = n / size;
        for (uint32_t start = 0; start < n; start += size) {
            for (uint32_t k = 0; k < half; k++) {
                float wr = f->cos_t[k * tstep], wi = f->sin_t[k * tstep];
                uint32_t a = start + k, b = a + half;
                /* Butterfly: x = W * X[b] (complex multiply), then
                 *   X[a]' = X[a] + x,   X[b]' = X[a] - x.
                 * 蝶形运算：x = W * X[b]（复数乘法），然后
                 *   X[a]' = X[a] + x，  X[b]' = X[a] - x。 */
                float xr = re[b] * wr - im[b] * wi;
                float xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr; im[b] = im[a] - xi;
                re[a] += xr;        im[a] += xi;
            }
        }
    }
    /* HINT: to check the FFT, feed a cosine of exactly k0 cycles per n
     * samples: re[k0] and re[n-k0] should both be n/2, all else ~0.
     * 提示：要检验 FFT，可输入每 n 个样本恰好 k0 个周期的余弦：
     * re[k0] 和 re[n-k0] 都应为 n/2，其余均约为 0。 */
}
