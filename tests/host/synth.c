/* synth.c -- see synth.h
 * synth.c -- 参见 synth.h
 *
 * A source-filter speech model, the classic textbook one:
 *   source = glottal pulse train at f0 (voice pitch), or noise (consonant)
 *   filter = three 2-pole resonators at the vowel's formants F1..F3
 * It is not natural speech, but it has what the practice code measures:
 * pitch, spectral envelope per vowel, syllable rhythm and pauses. Because it
 * is deterministic (seeded RNG), every test run produces identical audio.
 * HINT: to test a new vowel, add its formants in formants() below.
 * 经典教科书式的源-滤波器（source-filter）语音模型：
 *   源（source）= 频率为 f0（嗓音音高）的声门脉冲串，或噪声（辅音）
 *   滤波器（filter）= 位于元音共振峰 F1..F3 处的三个 2 极点谐振器
 * 它不是自然语音，但具备练习代码所测量的内容：音高、每个元音的频谱包络、
 * 音节节奏和停顿。由于它是确定性的（带种子的 RNG），每次测试运行都会生成
 * 完全相同的音频。
 * 提示（HINT）：要测试新的元音，请在下面的 formants() 中加入它的共振峰。 */
#include "synth.h"
#include <math.h>
#include <string.h>

#define FS 16000.0f
#define PI 3.14159265f

/* 2-pole resonator: y[n] = b0*x[n] + a1*y[n-1] + a2*y[n-2] */
/* 2 极点谐振器：y[n] = b0*x[n] + a1*y[n-1] + a2*y[n-2] */
typedef struct { float b0, a1, a2, y1, y2; } reson_t;

/* Pole radius from bandwidth bw (Hz), pole angle from centre frequency f.
 * b0 = 1 - rad roughly normalises the peak gain.
 * 极点半径由带宽 bw（Hz）决定，极点角度由中心频率 f 决定。
 * b0 = 1 - rad 大致把峰值增益归一化。 */
static void reson_init(reson_t *r, float f, float bw)
{
    float rad = expf(-PI * bw / FS);
    r->a1 = 2.0f * rad * cosf(2.0f * PI * f / FS);
    r->a2 = -rad * rad;
    r->b0 = 1.0f - rad;
    r->y1 = r->y2 = 0.0f;
}
static float reson_run(reson_t *r, float x)
{
    float y = r->b0 * x + r->a1 * r->y1 + r->a2 * r->y2;
    r->y2 = r->y1; r->y1 = y;
    return y;
}

/* Typical adult formant frequencies (Hz) for 5 vowels (Peterson-Barney style
 * averages). Different vowels = different spectral envelopes, which is what
 * the comparison's features must tell apart.
 * 5 个元音的典型成人共振峰频率（Hz）（Peterson-Barney 风格的平均值）。
 * 不同元音 = 不同频谱包络，而这正是比较所用的特征必须区分的。 */
static void formants(char v, float *f)
{
    switch (v) {
    case 'a': f[0] = 730; f[1] = 1090; f[2] = 2440; break;
    case 'i': f[0] = 270; f[1] = 2290; f[2] = 3010; break;
    case 'u': f[0] = 300; f[1] = 870;  f[2] = 2240; break;
    case 'e': f[0] = 530; f[1] = 1840; f[2] = 2480; break;
    default:  f[0] = 570; f[1] = 840;  f[2] = 2410; break;   /* 'o' */
    }
}

#define MAX_MELODY 32
static float g_melody[MAX_MELODY];              /* semitones per syllable, see synth_set_melody() / 每个音节的半音数，参见 synth_set_melody() */

void synth_set_melody(const float *st, int n)
{
    memset(g_melody, 0, sizeof g_melody);
    for (int k = 0; st && k < n && k < MAX_MELODY; k++) g_melody[k] = st[k];
}

/* Small LCG (Numerical Recipes constants): repeatable noise, no libc rand() */
/* 小型 LCG（Numerical Recipes 常数）：可重复的噪声，不使用 libc 的 rand() */
static uint32_t rng(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s; }
static float frand(uint32_t *s)  { return (float)(rng(s) >> 8) / 8388608.0f - 1.0f; }

float synth_syl_start(const syl_t *syl, int k, float stretch, float pause_s, float lead_s)
{
    float t = lead_s;
    for (int i = 0; i < k; i++) t += syl[i].dur_s * stretch + pause_s * stretch;
    return t;
}

/* Per syllable: optional consonant noise for the first quarter, then the
 * vowel. env is a 25 ms (400 sample) fade in/out to avoid clicks. f0 gets the
 * melody offset (glide) and a slow 3 Hz +-5 % wobble so the pitch is not
 * perfectly flat, like a real voice. 's' noise is high-pass-ish (pre-emphasis
 * style difference), 't'/'k' are plain white bursts.
 * 每个音节：前四分之一可选地为辅音噪声，然后是元音。env 是 25 ms（400 个采样）
 * 的淡入/淡出，用于避免咔嗒声。f0 加上旋律偏移（glide）以及缓慢的 3 Hz +-5 %
 * 抖动，使音高不会完全平直，就像真实嗓音一样。's' 的噪声近似高通（预加重式的
 * 差分），'t'/'k' 则是普通的白噪声突发。 */
uint32_t synth_render(const syl_t *syl, int n, float f0, float stretch, float pause_s,
                      float lead_s, float noise_db, int16_t *out, uint32_t cap, uint32_t seed)
{
    uint32_t pos = 0, s = seed ? seed : 1u;
    float noise_amp = 32767.0f * powf(10.0f, noise_db / 20.0f);
    float phase = 0.0f;
#define EMIT(v) do { if (pos < cap) out[pos++] = (int16_t)fmaxf(-32768.0f, fminf(32767.0f, (v) + noise_amp * frand(&s))); } while (0)

    for (uint32_t i = 0; i < (uint32_t)(lead_s * FS); i++) EMIT(0.0f);
    for (int k = 0; k < n; k++) {
        /* sentence melody: semitone offset for this syllable */
        /* 句子旋律：该音节的半音偏移 */
        float glide = powf(2.0f, (k < MAX_MELODY ? g_melody[k] : 0.0f) / 12.0f);
        float f[3];
        reson_t r[3];
        formants(syl[k].vowel, f);
        for (int j = 0; j < 3; j++) reson_init(&r[j], f[j], 80.0f + 40.0f * j);

        uint32_t total = (uint32_t)(syl[k].dur_s * stretch * FS);
        uint32_t cons = syl[k].consonant ? total / 4u : 0u;
        for (uint32_t i = 0; i < total; i++) {
            float env = fminf(1.0f, fminf((float)i / 400.0f, (float)(total - i) / 400.0f));
            float v;
            if (i < cons) {                                  /* consonant: shaped noise / 辅音：整形噪声 */
                float nz = frand(&s);
                v = 2500.0f * env * (syl[k].consonant == 's' ? nz - 0.9f * (i ? out[pos - 1] / 32768.0f : 0.0f) : nz);
            } else {
                float f0t = glide * f0 * (1.0f + 0.05f * sinf(2.0f * PI * 3.0f * (float)i / FS));  /* intonation / 语调 */
                phase += f0t / FS;
                float pulse = 0.0f;
                if (phase >= 1.0f) { phase -= 1.0f; pulse = 1.0f; }
                float y = 0.0f;
                for (int j = 0; j < 3; j++) y += reson_run(&r[j], pulse) * (j == 0 ? 1.0f : 0.6f);
                v = 60000.0f * env * y;
            }
            EMIT(v);
        }
        for (uint32_t i = 0; i < (uint32_t)(pause_s * stretch * FS); i++) EMIT(0.0f);
    }
    for (uint32_t i = 0; i < (uint32_t)(0.4f * FS); i++) EMIT(0.0f);
#undef EMIT
    return pos;
}
