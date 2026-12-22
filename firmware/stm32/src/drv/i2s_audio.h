/*
 * i2s_audio.h -- two full-duplex I2S ports with circular DMA (RM0090 sections 28, 10).
 * i2s_audio.h —— 两个使用循环 DMA 的全双工 I2S 端口（RM0090 第 28、10 节）。
 *
 *   I2S_PORT_CODEC : I2S2 (TX) + I2S2ext (RX)  <-> WM8960 (wired headset / speaker)
 *   I2S_PORT_BT    : I2S3 (TX) + I2S3ext (RX)  <-> FSC-BT1036C Bluetooth module (slave)
 *
 *   I2S_PORT_CODEC：I2S2（TX）+ I2S2ext（RX）<-> WM8960（有线耳机/扬声器）
 *   I2S_PORT_BT   ：I2S3（TX）+ I2S3ext（RX）<-> FSC-BT1036C 蓝牙模块（从机）
 *
 * Both are masters, Philips I2S, 16-bit data in 16-bit slots (32 BCLK per
 * frame, Philips format: what the module expects with AT+I2SCFG=3), MCK output enabled so both
 * ports use the same divider from the shared PLLI2S. Both always run at the
 * same sample rate.
 * 两者都是主机，Philips I2S 格式，16 位数据放在 16 位时隙中（每帧 32 个 BCLK，
 * Philips 格式：即模块在 AT+I2SCFG=3 时所期望的格式），使能 MCK 输出，使两个端口
 * 从共享的 PLLI2S 使用相同的分频器。两者始终以相同的采样率运行。
 *
 * DMA request mapping (RM0090 Table 42, DMA1):
 *   SPI2_TX      Stream4 Ch0     I2S2_EXT_RX  Stream3 Ch3
 *   SPI3_TX      Stream7 Ch0     I2S3_EXT_RX  Stream2 Ch2
 * DMA 请求映射（RM0090 Table 42，DMA1），见上表。
 *
 * Every half-buffer (I2S_HALF_FRAMES stereo frames) the driver calls
 *   i2s_tx_fill(port, dst, frames)   -- you must write frames*2 int16
 *   i2s_rx_data(port, src, frames)   -- recorded stereo frames
 * from the DMA interrupt. They are weak functions implemented by the audio
 * engine (audio/audio_engine.c); keep them short.
 * 每半个缓冲区（I2S_HALF_FRAMES 个立体声帧），驱动会在 DMA 中断中调用
 *   i2s_tx_fill(port, dst, frames)   -- 必须写入 frames*2 个 int16
 *   i2s_rx_data(port, src, frames)   -- 录到的立体声帧
 * 它们是弱函数（weak），由音频引擎（audio/audio_engine.c）实现；要保持简短。
 */
#ifndef I2S_AUDIO_H
#define I2S_AUDIO_H

#include <stdint.h>

#define I2S_HALF_FRAMES 240u          /* 5 ms at 48 kHz, 15 ms at 16 kHz. Must be a
                                         multiple of 3: at 48 kHz Bluetooth with a
                                         16 kHz engine, each half = 80 engine frames
                                         48 kHz 时为 5 ms，16 kHz 时为 15 ms。必须是
                                         3 的倍数：蓝牙 48 kHz、引擎 16 kHz 时，
                                         每半个缓冲区 = 80 个引擎帧 */

typedef enum { I2S_PORT_CODEC = 0, I2S_PORT_BT = 1, I2S_PORT_COUNT } i2s_port_t;

int      i2s_audio_start(uint32_t sample_rate);  /* (re)starts both ports, 0 ok / （重新）启动两个端口，0 表示成功 */
void     i2s_audio_stop(void);
uint32_t i2s_audio_rate(void);
uint32_t i2s_audio_underruns(void);  /* DMA error count (TEIF/DMEIF), not underruns / DMA 错误计数（TEIF/DMEIF），并非欠载次数 */

void i2s_tx_fill(i2s_port_t port, int16_t *dst, uint32_t frames);
void i2s_rx_data(i2s_port_t port, const int16_t *src, uint32_t frames);

#endif
