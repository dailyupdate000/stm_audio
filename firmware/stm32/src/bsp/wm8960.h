/*
 * wm8960.h -- Cirrus/Wolfson WM8960 codec (I2C 0x1A, I2S slave).
 * Outputs : HP (3.5 mm TRRS jack) and SPK (1 W class-D, on-board speaker).
 * Inputs  : LINPUT1 = headset mic (jack ring 2, CTIA), RINPUT1 = on-board mic.
 * Clock   : MCLK = 256 fs from the STM32 (I2S2_MCK), so no codec PLL is used.
 *           Waveshare "WM8960 Audio HAT" users: see hardware/README.md, the
 *           HAT's own crystal must be disconnected or WM8960_USE_PLL set.
 */
#ifndef WM8960_H
#define WM8960_H

#include <stdint.h>

typedef enum { WM_MIC_HEADSET = 0, WM_MIC_ONBOARD = 1 } wm_mic_t;

int  wm8960_init(void);                 /* 0 ok, <0 if the codec does not ACK */
void wm8960_set_volume(uint32_t pct);   /* 0..100, applies to HP or SPK, whichever is active */
void wm8960_select_output(int headphones);   /* 1 = HP (speaker muted), 0 = speaker */
void wm8960_select_mic(wm_mic_t mic);
void wm8960_set_mic_gain(uint32_t db);  /* 0, 13, 20 or 29 dB boost + PGA */
void wm8960_mute(int mute);             /* soft mute of the DAC */
void wm8960_power_down(void);           /* before STOP mode */

#endif
