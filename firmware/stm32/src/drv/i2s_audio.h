/*
 * i2s_audio.h -- two full-duplex I2S ports with circular DMA (RM0090 sections 28, 10).
 *
 *   I2S_PORT_CODEC : I2S2 (TX) + I2S2ext (RX)  <-> WM8960 (wired headset / speaker)
 *   I2S_PORT_BT    : I2S3 (TX) + I2S3ext (RX)  <-> FSC-BT1036C Bluetooth module (slave)
 *
 * Both are masters, Philips I2S, 16-bit data in 16-bit slots (32 BCLK per
 * frame, Philips format: what the module expects with AT+I2SCFG=3), MCK output enabled so both
 * ports use the same divider from the shared PLLI2S. Both always run at the
 * same sample rate.
 *
 * DMA request mapping (RM0090 Table 42, DMA1):
 *   SPI2_TX      Stream4 Ch0     I2S2_EXT_RX  Stream3 Ch3
 *   SPI3_TX      Stream7 Ch0     I2S3_EXT_RX  Stream2 Ch2
 *
 * Every half-buffer (I2S_HALF_FRAMES stereo frames) the driver calls
 *   i2s_tx_fill(port, dst, frames)   -- you must write frames*2 int16
 *   i2s_rx_data(port, src, frames)   -- recorded stereo frames
 * from the DMA interrupt. They are weak functions implemented by the audio
 * engine (audio/audio_engine.c); keep them short.
 */
#ifndef I2S_AUDIO_H
#define I2S_AUDIO_H

#include <stdint.h>

#define I2S_HALF_FRAMES 240u          /* 5 ms at 48 kHz, 15 ms at 16 kHz. Must be a
                                         multiple of 3: at 48 kHz Bluetooth with a
                                         16 kHz engine, each half = 80 engine frames */

typedef enum { I2S_PORT_CODEC = 0, I2S_PORT_BT = 1, I2S_PORT_COUNT } i2s_port_t;

int      i2s_audio_start(uint32_t sample_rate);  /* (re)starts both ports, 0 ok */
void     i2s_audio_stop(void);
uint32_t i2s_audio_rate(void);
uint32_t i2s_audio_underruns(void);  /* DMA error count (TEIF/DMEIF), not underruns */

void i2s_tx_fill(i2s_port_t port, int16_t *dst, uint32_t frames);
void i2s_rx_data(i2s_port_t port, const int16_t *src, uint32_t frames);

#endif
