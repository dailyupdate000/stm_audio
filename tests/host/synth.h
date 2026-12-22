/*
 * synth.h -- tiny "speech-like" signal generator for offline tests.
 * Each syllable is a glottal pulse train (pitch f0) through three formant
 * resonators (the vowel), optionally preceded by a noise burst (consonant).
 * Different f0 = different speaker; stretch = different speaking speed.
 * synth.h —— 用于离线测试的小型"类语音"信号发生器。
 * 每个音节是一串声门脉冲（音高 f0）经过三个共振峰谐振器（构成元音），前面可选
 * 加一段噪声爆发（构成辅音）。不同的 f0 = 不同的说话人；stretch = 不同的语速。
 */
#ifndef SYNTH_H
#define SYNTH_H

#include <stdint.h>

typedef struct { char vowel; char consonant; /* 0 or 's','t','k' / 0 或 's','t','k' */ float dur_s; } syl_t;

/* Renders syllables (with 'pause' seconds of silence between them, and
 * lead/tail silence) at 16 kHz into out. Returns samples written.
 * 以 16 kHz 把音节渲染到 out 中（音节之间有 'pause' 秒静音，首尾也有静音）。
 * 返回写入的样本数。 */
uint32_t synth_render(const syl_t *syl, int n, float f0, float stretch, float pause_s,
                      float lead_s, float noise_db, int16_t *out, uint32_t cap, uint32_t seed);
/* Sentence melody for the following synth_render() calls: st[k] is the
 * pitch of syllable k in semitones above f0 (n values; missing ones = 0).
 * Pass NULL for a flat melody (the default). Examples used by the tests:
 *   question  {0,0,0,0,0,1,4,8}    rise on the last syllables
 *   statement {3,3,2,2,1,0,-2,-4}  gentle fall
 * 供后续 synth_render() 调用使用的句子旋律：st[k] 是音节 k 高于 f0 的音高，
 * 单位为半音（共 n 个值；缺少的按 0 处理）。传 NULL 表示平调（默认）。测试中
 * 使用的示例：question（疑问句）在最后几个音节上扬；statement（陈述句）平缓下降。 */
void synth_set_melody(const float *st, int n);
/* Start time (s) of syllable k in a render with the same parameters.
 * 在相同参数的渲染中，音节 k 的起始时间（秒）。 */
float synth_syl_start(const syl_t *syl, int k, float stretch, float pause_s, float lead_s);

#endif
