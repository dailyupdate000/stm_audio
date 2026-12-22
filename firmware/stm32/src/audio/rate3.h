/*
 * rate3.h -- convert 16 kHz <-> 48 kHz (factor 3) for the Bluetooth module.
 * rate3.h —— 为蓝牙模块做 16 kHz <-> 48 kHz（3 倍）采样率转换。
 *
 * Why: the Bluetooth module (FSC-BT1036C) is set to ONE fixed I2S format,
 * 48 kHz (AT+I2SCFG=3, AT+HFPSR=48000), for both music and voice. Changing
 * it means a module restart, which would drop the headset. The practice
 * pipeline, however, works at 16 kHz (speech features, pitch, recording).
 * So when the engine runs at 16 kHz and the route is Bluetooth, the audio
 * engine converts at the I2S boundary, inside the DMA interrupt:
 * 原因：蓝牙模块（FSC-BT1036C）被设为唯一一种固定的 I2S 格式，即 48 kHz
 * （AT+I2SCFG=3，AT+HFPSR=48000），音乐和语音都用它。要改变它就得重启模块，
 * 而这会断开耳机。然而练习处理链路工作在 16 kHz（语音特征、音高、录音）。
 * 因此当引擎运行在 16 kHz 且音频路由为蓝牙时，音频引擎在 I2S 边界处、
 * 在 DMA 中断内部进行转换：
 *
 *   engine 16 kHz --up3--> I2S3 48 kHz --> module --> headset (HFP)
 *   engine 16 kHz <-down3-- I2S3 48 kHz <-- module <-- headset microphone
 *
 * （上图：引擎 16 kHz 经 up3 升采样到 I2S3 48 kHz，再经模块送往耳机（HFP）；
 * 耳机麦克风的声音经模块、I2S3 48 kHz，由 down3 降采样回引擎 16 kHz。）
 *
 * Filter: 48-tap linear-phase low-pass (Kaiser window, beta 8, cut-off
 * 7 kHz at 48 kHz). Pass band flat to 0.0002 dB up to 3.4 kHz and -1.3 dB at
 * 6 kHz; images and aliases above 10 kHz are at least 81 dB down. (Bluetooth
 * voice is 8 kHz wide at best: wide-band speech, mSBC.) Delay: 0.5 ms.
 * Design script and maths: docs/algorithms.md section 2.1.
 * 滤波器：48 阶（tap）线性相位低通（Kaiser 窗，beta 8，在 48 kHz 下截止频率
 * 7 kHz）。通带在 3.4 kHz 以内平坦度在 0.0002 dB 之内，6 kHz 处为 -1.3 dB；
 * 10 kHz 以上的镜像和混叠至少衰减 81 dB。（蓝牙语音最多只有 8 kHz 带宽：
 * 宽带语音，mSBC。）延迟：0.5 ms。设计脚本与数学推导见 docs/algorithms.md
 * 第 2.1 节。
 *
 * Cost on the STM32F429/F407 (same core, same 168 MHz): about 1.5 M multiply-adds per second for up3 (stereo)
 * and 0.8 M for down3. At 3-4 cycles per tap (loads + multiply-add) that is
 * roughly 3-6 % of the CPU at 168 MHz: an estimate, to be measured.
 * 在 STM32F429/F407 上的开销（相同内核，同为 168 MHz）：up3（立体声）每秒约
 * 1.5 M 次乘加，down3 约 0.8 M 次。按每个 tap 3-4 个周期（加载 + 乘加）计算，
 * 约占 168 MHz CPU 的 3-6 %：这是估计值，有待实测。
 */
#ifndef RATE3_H
#define RATE3_H

#include <stdint.h>

#define RATE3_TAPS   48u
#define RATE3_PHASE  (RATE3_TAPS / 3u)      /* 16 taps per output phase / 每个输出相位 16 个 tap */

typedef struct {
    int16_t  hist[2][2u * RATE3_PHASE];     /* per channel, doubled ring: contiguous reads / 每声道一个双倍长度环形缓冲区：可连续读取 */
    uint32_t pos;
} up3_t;

typedef struct {
    int16_t  hist[2u * RATE3_TAPS];
    uint32_t pos, phase;
} down3_t;

void     up3_init(up3_t *u);
/* in: n stereo frames at 16 kHz; out: 3*n stereo frames at 48 kHz. */
/* 输入：n 个 16 kHz 立体声帧；输出：3*n 个 48 kHz 立体声帧。 */
void     up3_run(up3_t *u, const int16_t *in, uint32_t n, int16_t *out);

void     down3_init(down3_t *d);
/* in: n stereo frames at 48 kHz, the LEFT slot is used (the module sends the
 * microphone there); out: mono 16 kHz samples. Returns how many were written
 * (n/3, give or take one, depending on the running phase).
 * 输入：n 个 48 kHz 立体声帧，只使用左（LEFT）声道时隙（模块把麦克风信号放在
 * 那里）；输出：16 kHz 单声道采样。返回写出的采样数（n/3，视当前相位可能
 * 多一个或少一个）。 */
uint32_t down3_run(down3_t *d, const int16_t *in, uint32_t n, int16_t *out);

extern const int16_t rate3_coef[RATE3_TAPS];   /* Q15, gain 3 (each phase sums to 32768) / Q15，增益 3（每个相位的系数之和为 32768） */

#endif
