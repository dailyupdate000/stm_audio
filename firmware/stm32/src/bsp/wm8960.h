/*
 * wm8960.h -- Cirrus/Wolfson WM8960 codec (I2C 0x1A, I2S slave).
 * Outputs : HP (3.5 mm TRRS jack) and SPK (1 W class-D, on-board speaker).
 * Inputs  : LINPUT1 = headset mic (jack ring 2, CTIA), RINPUT1 = on-board mic.
 * Clock   : MCLK = 256 fs from the STM32 (I2S2_MCK), so no codec PLL is used.
 *           Waveshare "WM8960 Audio HAT" users: see hardware/README.md, the
 *           HAT's own crystal must be disconnected or WM8960_USE_PLL set.
 * wm8960.h —— Cirrus/Wolfson WM8960 编解码器（I2C 地址 0x1A，I2S 从机）。
 * 输出：HP（3.5 mm TRRS 耳机插座）和 SPK（1 W D 类功放，板载扬声器）。
 * 输入：LINPUT1 = 耳机麦克风（插座 ring 2，CTIA 标准），RINPUT1 = 板载麦克风。
 * 时钟：MCLK = 256 fs，由 STM32 提供（I2S2_MCK），因此不使用编解码器内部 PLL。
 *       使用 Waveshare "WM8960 Audio HAT" 的用户：见 hardware/README.md，
 *       必须断开 HAT 自带的晶振，或者设置 WM8960_USE_PLL。
 */
#ifndef WM8960_H
#define WM8960_H

#include <stdint.h>

typedef enum { WM_MIC_HEADSET = 0, WM_MIC_ONBOARD = 1 } wm_mic_t;

int  wm8960_init(void);                 /* 0 ok, <0 if the codec does not ACK / 0 表示成功，编解码器无 ACK 时 <0 */
void wm8960_set_volume(uint32_t pct);   /* 0..100, applies to HP or SPK, whichever is active / 0..100，作用于当前启用的 HP 或 SPK */
void wm8960_select_output(int headphones);   /* 1 = HP (speaker muted), 0 = speaker / 1 = HP（扬声器静音），0 = 扬声器 */
void wm8960_select_mic(wm_mic_t mic);
void wm8960_set_mic_gain(uint32_t db);  /* 0, 13, 20 or 29 dB boost + PGA / 0、13、20 或 29 dB 增强（boost）+ PGA */
void wm8960_mute(int mute);             /* soft mute of the DAC / DAC 软静音 */
void wm8960_power_down(void);           /* before STOP mode / 进入 STOP 模式之前调用 */

#endif
