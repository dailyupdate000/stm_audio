/*
 * gpio.h -- tiny register-level GPIO helpers (RM0090 section 8).
 * Pins are passed as (port, pin) pairs so board.h macros work directly:
 *     gpio_af(PIN_I2C1_SCL, 4, GPIO_OD | GPIO_PULLUP);
 * gpio.h —— 极简的寄存器级 GPIO 辅助函数（RM0090 第 8 节）。
 * 引脚以 (port, pin) 对的形式传入，因此可以直接使用 board.h 中的宏（见上例）。
 */
#ifndef GPIO_H
#define GPIO_H

#include "stm32f4xx.h"
#include <stdint.h>

/* option flags */
/* 选项标志 */
#define GPIO_PP         0x00u   /* push-pull (default) / 推挽（默认） */
#define GPIO_OD         0x01u   /* open drain / 开漏 */
#define GPIO_PULLUP     0x02u
#define GPIO_PULLDOWN   0x04u
#define GPIO_SPEED_LOW  0x00u
#define GPIO_SPEED_HIGH 0x08u   /* 50-100 MHz edge rate / 50-100 MHz 边沿速率 */

void gpio_clock_enable(GPIO_TypeDef *port);
void gpio_out(GPIO_TypeDef *port, uint32_t pin, uint32_t flags);
void gpio_in(GPIO_TypeDef *port, uint32_t pin, uint32_t flags);
void gpio_af(GPIO_TypeDef *port, uint32_t pin, uint32_t af, uint32_t flags);
void gpio_analog(GPIO_TypeDef *port, uint32_t pin);

static inline void gpio_write(GPIO_TypeDef *port, uint32_t pin, int level)
{
    port->BSRR = level ? (1u << pin) : (1u << (pin + 16u));
}
static inline int gpio_read(GPIO_TypeDef *port, uint32_t pin)
{
    return (int)((port->IDR >> pin) & 1u);
}
static inline void gpio_toggle(GPIO_TypeDef *port, uint32_t pin)
{
    port->ODR ^= (1u << pin);
}

#endif
