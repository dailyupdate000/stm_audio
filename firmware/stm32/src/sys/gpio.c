/* gpio.c -- see gpio.h. Reference: RM0090 section 8.4 (GPIO registers). */
/*
 * Minimal register-level GPIO configuration (no HAL). Every pin setup in the
 * firmware goes through these four calls, usually with the PIN_xxx macros
 * from board/board.h, which expand to "GPIOx, n" (port, pin number 0..15).
 *
 * Called from init code only (board_init, driver *_init functions), never
 * from interrupts. The read-modify-write of MODER etc. is not atomic, so do
 * not reconfigure pins of the same port from an ISR and the main loop at the
 * same time. Pin levels are set with gpio_write()/BSRR (see gpio.h), which
 * IS atomic.
 *
 * Register field encodings used below (RM0090 8.4):
 *   MODER   2 bits/pin: 0 input, 1 output, 2 alternate function, 3 analog
 *   OTYPER  1 bit/pin : 0 push-pull, 1 open drain
 *   OSPEEDR 2 bits/pin: 0 low, 1 medium, 2 fast, 3 high
 *   PUPDR   2 bits/pin: 0 none, 1 pull-up, 2 pull-down
 *   AFR[0]  4 bits/pin for pins 0..7, AFR[1] for pins 8..15 (AF0..AF15)
 *
 * HINT: the AF number for a peripheral pin is in the datasheet's
 *       "Alternate function mapping" table: STM32F429 (PCB) DS9405 Table 12,
 *       pp. 75-85; STM32F407 (Discovery) DS8626 Table 9. Every AF this
 *       firmware uses is the same on both (e.g. USART1 = AF7, SPI1 = AF5,
 *       I2C1 = AF4). A wrong AF number is the usual reason a peripheral
 *       "does nothing" on the pins.
 */
#include "gpio.h"

/* Turn on the AHB1 clock of a GPIO port. Safe to call repeatedly. */
void gpio_clock_enable(GPIO_TypeDef *port)
{
    /* GPIOA..GPIOI are AHB1ENR bits 0..8, spaced 0x400 apart */
    uint32_t idx = ((uint32_t)port - (uint32_t)GPIOA) / 0x400u;
    RCC->AHB1ENR |= (1u << idx);
    (void)RCC->AHB1ENR;                         /* settle delay after enable */
    /* (RM0090 notes a 2-cycle delay after a clock enable before the
     * peripheral registers can be accessed; the dummy read-back covers it.) */
}

/*
 * Shared worker: set mode, output type, speed and pull for one pin.
 *   mode  : MODER code (0 in, 1 out, 2 AF, 3 analog), see table at the top
 *   flags : GPIO_OD / GPIO_PULLUP / GPIO_PULLDOWN / GPIO_SPEED_HIGH (gpio.h)
 * Speed is medium (code 1) unless GPIO_SPEED_HIGH is given (code 3).
 * Each line clears the pin's field with a mask, then ORs in the new value.
 */
static void gpio_cfg(GPIO_TypeDef *port, uint32_t pin, uint32_t mode, uint32_t flags)
{
    gpio_clock_enable(port);
    uint32_t p2 = pin * 2u;                     /* bit offset of 2-bit fields */
    port->MODER   = (port->MODER   & ~(3u << p2)) | (mode << p2);
    port->OTYPER  = (port->OTYPER  & ~(1u << pin)) | ((flags & GPIO_OD) ? (1u << pin) : 0u);
    port->OSPEEDR = (port->OSPEEDR & ~(3u << p2)) | (((flags & GPIO_SPEED_HIGH) ? 3u : 1u) << p2);
    /* PULLUP wins if both pull flags are given (2 = pull-down) */
    uint32_t pupd = (flags & GPIO_PULLUP) ? 1u : (flags & GPIO_PULLDOWN) ? 2u : 0u;
    port->PUPDR   = (port->PUPDR   & ~(3u << p2)) | (pupd << p2);
}

/* Thin wrappers: output, input, analog (ADC pins; also lowest leakage for
 * unused pins). Analog mode ignores pulls, hence flags = 0. */
void gpio_out(GPIO_TypeDef *port, uint32_t pin, uint32_t flags)  { gpio_cfg(port, pin, 1u, flags); }
void gpio_in(GPIO_TypeDef *port, uint32_t pin, uint32_t flags)   { gpio_cfg(port, pin, 0u, flags); }
void gpio_analog(GPIO_TypeDef *port, uint32_t pin)               { gpio_cfg(port, pin, 3u, 0u); }

/*
 * Put a pin in alternate-function mode and select AF number 'af' (0..15).
 * The mode is switched before the AF number is written; for an output-type
 * AF the pin may briefly drive the previous AF's signal (normally AF0).
 * HINT: for I2C pass GPIO_OD | GPIO_PULLUP; for fast SPI/I2S clocks add
 *       GPIO_SPEED_HIGH.
 */
void gpio_af(GPIO_TypeDef *port, uint32_t pin, uint32_t af, uint32_t flags)
{
    gpio_cfg(port, pin, 2u, flags);
    volatile uint32_t *afr = &port->AFR[pin >> 3];      /* AFR[0] pins 0-7, AFR[1] 8-15 */
    uint32_t sh = (pin & 7u) * 4u;                      /* 4-bit field per pin */
    *afr = (*afr & ~(0xFu << sh)) | ((af & 0xFu) << sh);
}
