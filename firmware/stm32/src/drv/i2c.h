/*
 * i2c.h -- I2C1 master, 400 kHz, polled with timeouts (RM0090 section 27).
 * Shared by the WM8960 codec (0x1A) and the OLED (0x3C). Not re-entrant:
 * call only from the main loop, never from an interrupt.
 */
#ifndef I2C_H
#define I2C_H

#include <stdint.h>

void i2c_init(void);
/* Writes prefix (0..2 bytes) then data. Returns 0 on success, <0 on NACK/timeout. */
int  i2c_write(uint8_t addr7, const uint8_t *prefix, uint32_t nprefix,
               const uint8_t *data, uint32_t n);
int  i2c_probe(uint8_t addr7);              /* 0 if a device ACKs */
uint32_t i2c_error_count(void);

#endif
