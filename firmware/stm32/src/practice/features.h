/*
 * features.h -- streaming log-mel feature extractor for speech comparison.
 * features.h —— 用于语音比对的流式 log-mel 特征提取器。
 *
 * Input : mono int16 at 16 kHz (FEAT_FS)
 * Frame : 25 ms Hamming window, 20 ms hop, 512-point FFT
 * Output: per frame
 *           - 20 mel bands (100..7600 Hz) and the frame energy, each one byte
 *             in 0.5 dB steps: q = (dB + 100) * 2, so 0 = -100 dBFS;
 *           - the voice pitch (fundamental frequency F0) as one byte in
 *             quarter-semitone steps above 50 Hz, 0 = unvoiced (FEAT_PITCH_*).
 *         22 bytes per 20 ms -> 12 s phrase = 13.2 KB.
 * 输入：16 kHz 单声道 int16（FEAT_FS）
 * 帧：  25 ms 汉明窗（Hamming window），20 ms 帧移，512 点 FFT
 * 输出：每帧
 *           - 20 个 mel 频带（100..7600 Hz）和帧能量，各占一个字节，
 *             以 0.5 dB 为步长：q = (dB + 100) * 2，因此 0 = -100 dBFS；
 *           - 语音音高（基频 F0），占一个字节，以 50 Hz 以上的四分之一
 *             半音为步长，0 = 清音/无声（FEAT_PITCH_*）。
 *         每 20 ms 22 字节 -> 12 s 的句子 = 13.2 KB。
 *
 * Two kinds of information, used for two different questions:
 * 两类信息，分别回答两个不同的问题：
 *
 *   WHAT was said  -> log-mel bands. They describe the spectral envelope
 *                     (vowel formants, hiss of "s", burst of "t") and are
 *                     fairly independent of the speaker's pitch, so a
 *                     learner's voice can be compared with a native
 *                     speaker's recording (practice/compare.c, words).
 *   HOW it was said -> pitch. The melody of the sentence: a question rises
 *                     at the end, a statement falls, Chinese/Vietnamese use
 *                     pitch to tell words apart (compare.c, intonation).
 *
 *   说了什么 -> log-mel 频带。它们描述频谱包络（元音共振峰、"s" 的嘶声、
 *               "t" 的爆破），且与说话人的音高基本无关，因此学习者的声音
 *               可以与母语者的录音进行比较（practice/compare.c，词语部分）。
 *   怎么说的 -> 音高。即句子的旋律：疑问句句尾上扬，陈述句下降，汉语/越南语
 *               用音高来区分词义（compare.c，语调部分）。
 *
 * Pitch estimation: YIN (de Cheveigne & Kawahara, JASA 2002), see feat_frame()
 * and docs/algorithms.md section 4.10.
 * 音高估计：YIN 算法（de Cheveigne & Kawahara, JASA 2002），见 feat_frame()
 * 和 docs/algorithms.md 第 4.10 节。
 */
#ifndef FEATURES_H
#define FEATURES_H

#include "platform.h"

#define FEAT_FS             16000u
#define FEAT_WIN            400u
#define FEAT_HOP            320u
#define FEAT_FFT            512u
#define FEAT_BANDS          20u
#define FEAT_MS_PER_FRAME   20u
#define FEAT_MAX_REF        600u        /* 12 s reference phrase / 12 s 的参考句子 */
#define FEAT_MAX_USER       850u        /* 17 s user attempt / 17 s 的用户尝试 */

/* Pitch range searched by YIN: 70..400 Hz covers men, women and most
 * children's speaking voices. One step = 1/4 semitone (3 % in frequency).
 * YIN 搜索的音高范围：70..400 Hz，涵盖男性、女性和大多数儿童的说话声音。
 * 一步 = 1/4 半音（频率上约 3 %）。 */
#define FEAT_PITCH_MIN_HZ   70.0f
#define FEAT_PITCH_MAX_HZ   400.0f
#define FEAT_PITCH_REF_HZ   50.0f       /* value 1 would be 50 Hz / 值 1 对应 50 Hz */
#define FEAT_PITCH_STEPS    4.0f        /* steps per semitone / 每个半音的步数 */
#define FEAT_PITCH_NONE     0u          /* unvoiced / silence / 清音/静音 */

#define FEAT_DB_TO_Q(db)    ((int)(((db) + 100.0f) * 2.0f + 0.5f))
#define FEAT_Q_TO_DB(q)     ((float)(q) * 0.5f - 100.0f)

typedef struct {
    uint8_t band[FEAT_BANDS];           /* log-mel, 0.5 dB steps / log-mel，步长 0.5 dB */
    uint8_t energy;                     /* frame energy, 0.5 dB steps / 帧能量，步长 0.5 dB */
    uint8_t pitch;                      /* F0, see feat_pitch_hz(); 0 = unvoiced / F0，见 feat_pitch_hz()；0 = 清音 */
} feat_frame_t;

typedef struct {
    feat_frame_t *frames;
    uint32_t cap, count;
    int16_t  pend[FEAT_WIN];
    uint32_t pend_len;
    uint32_t dropped;                   /* frames lost because cap was reached / 因达到 cap 而丢弃的帧数 */
} feat_stream_t;

void feat_global_init(void);            /* tables; call once at boot / 初始化查找表；启动时调用一次 */
void feat_init(feat_stream_t *fs, feat_frame_t *storage, uint32_t cap);
void feat_push(feat_stream_t *fs, const int16_t *mono16k, uint32_t n);
/* Compute one frame from FEAT_WIN samples (used by feat_push and tests). */
/* 由 FEAT_WIN 个采样计算一帧（供 feat_push 和测试使用）。 */
void feat_frame(const int16_t *win400, feat_frame_t *out);

/* Pitch byte <-> frequency / semitones. Semitones are what the ear hears:
 * the same melody sung by a man (100 Hz) and a woman (200 Hz) differs by a
 * constant 12 semitones, so melodies are compared in semitones.
 * 音高字节 <-> 频率/半音。半音才是耳朵听到的：同一段旋律由男声（100 Hz）
 * 和女声（200 Hz）唱出，相差恒定的 12 个半音，因此旋律以半音为单位比较。 */
float   feat_pitch_hz(uint8_t q);              /* 0 for FEAT_PITCH_NONE / FEAT_PITCH_NONE 时为 0 */
float   feat_pitch_semitones(uint8_t q);       /* semitones above 50 Hz / 高于 50 Hz 的半音数 */
uint8_t feat_pitch_quantise(float hz);         /* 0 if hz <= 0 / hz <= 0 时为 0 */

#endif
