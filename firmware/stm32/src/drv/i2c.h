/*
 * i2c.h -- I2C1 master, 400 kHz, polled with timeouts (RM0090 section 27).
 * Shared by the WM8960 codec (0x1A), the OLED (0x3C) and, on the PCB, the
 * TUSB320 USB-C controller (0x60, drv/usb_port.c). Not re-entrant:
 * call only from the main loop, never from an interrupt.
 * i2c.h —— I2C1 主机，400 kHz，带超时的轮询方式（RM0090 第 27 节）。
 * 由 WM8960 编解码器（0x1A）、OLED（0x3C）以及 PCB 上的 TUSB320 USB-C
 * 控制器（0x60，drv/usb_port.c）共用。不可重入：只能在主循环中调用，
 * 绝不能在中断中调用。
 */
#ifndef I2C_H
#define I2C_H

#include <stdint.h>

void i2c_init(void);
/* Writes prefix (0..2 bytes) then data. Returns 0 on success, <0 on NACK/timeout. */
/* 先写 prefix（0..2 字节），再写 data。成功返回 0，NACK/超时返回 <0。 */
int  i2c_write(uint8_t addr7, const uint8_t *prefix, uint32_t nprefix,
               const uint8_t *data, uint32_t n);
int  i2c_probe(uint8_t addr7);              /* 0 if a device ACKs / 有器件应答（ACK）时返回 0 */
/* Reads one register: write reg, STOP, then read 1 byte. 0 ok, <0 error. */
/* 读取一个寄存器：写 reg，STOP，再读 1 字节。0 表示成功，<0 表示出错。 */
int  i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *val);
uint32_t i2c_error_count(void);

#endif
