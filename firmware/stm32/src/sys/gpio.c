/* gpio.c -- see gpio.h. Reference: RM0090 section 8.4 (GPIO registers). */
/* gpio.c —— 参见 gpio.h。参考：RM0090 第 8.4 节（GPIO 寄存器）。 */
/*
 * Minimal register-level GPIO configuration (no HAL). Every pin setup in the
 * firmware goes through these four calls, usually with the PIN_xxx macros
 * from board/board.h, which expand to "GPIOx, n" (port, pin number 0..15).
 * 最精简的寄存器级 GPIO 配置（不用 HAL）。固件中所有引脚配置都通过这四个
 * 函数完成，通常配合 board/board.h 中的 PIN_xxx 宏使用，这些宏展开为
 * "GPIOx, n"（端口，引脚号 0..15）。
 *
 * Called from init code only (board_init, driver *_init functions), never
 * from interrupts. The read-modify-write of MODER etc. is not atomic, so do
 * not reconfigure pins of the same port from an ISR and the main loop at the
 * same time. Pin levels are set with gpio_write()/BSRR (see gpio.h), which
 * IS atomic.
 * 只在初始化代码中调用（board_init、各驱动的 *_init 函数），绝不在中断中
 * 调用。对 MODER 等寄存器的读-改-写不是原子操作，所以不要同时在 ISR 和主
 * 循环中重新配置同一端口的引脚。引脚电平用 gpio_write()/BSRR 设置（见
 * gpio.h），这是原子操作。
 *
 * Register field encodings used below (RM0090 8.4):
 *   MODER   2 bits/pin: 0 input, 1 output, 2 alternate function, 3 analog
 *   OTYPER  1 bit/pin : 0 push-pull, 1 open drain
 *   OSPEEDR 2 bits/pin: 0 low, 1 medium, 2 fast, 3 high
 *   PUPDR   2 bits/pin: 0 none, 1 pull-up, 2 pull-down
 *   AFR[0]  4 bits/pin for pins 0..7, AFR[1] for pins 8..15 (AF0..AF15)
 * 下面用到的寄存器字段编码（RM0090 8.4）：
 *   MODER   每引脚 2 位：0 输入，1 输出，2 复用功能，3 模拟
 *   OTYPER  每引脚 1 位：0 推挽，1 开漏
 *   OSPEEDR 每引脚 2 位：0 低速，1 中速，2 快速，3 高速
 *   PUPDR   每引脚 2 位：0 无，1 上拉，2 下拉
 *   AFR[0]  引脚 0..7 每引脚 4 位，AFR[1] 用于引脚 8..15（AF0..AF15）
 *
 * HINT: the AF number for a peripheral pin is in the datasheet's
 *       "Alternate function mapping" table: STM32F429 (PCB) DS9405 Table 12,
 *       pp. 75-85; STM32F407 (Discovery) DS8626 Table 9. Every AF this
 *       firmware uses is the same on both (e.g. USART1 = AF7, SPI1 = AF5,
 *       I2C1 = AF4). A wrong AF number is the usual reason a peripheral
 *       "does nothing" on the pins.
 * 提示：外设引脚的 AF 编号见数据手册中的 "Alternate function mapping"
 *       （复用功能映射）表：STM32F429（PCB）DS9405 Table 12，pp. 75-85；
 *       STM32F407（Discovery）DS8626 Table 9。本固件用到的每个 AF 在两者上
 *       都相同（例如 USART1 = AF7，SPI1 = AF5，I2C1 = AF4）。AF 编号错误通常
 *       就是外设在引脚上"毫无反应"的原因。
 */
#include "gpio.h"

/* Turn on the AHB1 clock of a GPIO port. Safe to call repeatedly. */
/* 打开某个 GPIO 端口的 AHB1 时钟。可安全地重复调用。 */
void gpio_clock_enable(GPIO_TypeDef *port)
{
    /* GPIOA..GPIOI are AHB1ENR bits 0..8, spaced 0x400 apart */
    /* GPIOA..GPIOI 对应 AHB1ENR 的第 0..8 位，端口地址间隔 0x400 */
    uint32_t idx = ((uint32_t)port - (uint32_t)GPIOA) / 0x400u;
    RCC->AHB1ENR |= (1u << idx);
    (void)RCC->AHB1ENR;                         /* settle delay after enable / 使能后的稳定延时 */
    /* (RM0090 notes a 2-cycle delay after a clock enable before the
     * peripheral registers can be accessed; the dummy read-back covers it.)
     * （RM0090 指出，时钟使能后需等待 2 个周期才能访问外设寄存器；这次空的
     * 回读正好覆盖了这段延时。） */
}

/*
 * Shared worker: set mode, output type, speed and pull for one pin.
 *   mode  : MODER code (0 in, 1 out, 2 AF, 3 analog), see table at the top
 *   flags : GPIO_OD / GPIO_PULLUP / GPIO_PULLDOWN / GPIO_SPEED_HIGH (gpio.h)
 * Speed is medium (code 1) unless GPIO_SPEED_HIGH is given (code 3).
 * Each line clears the pin's field with a mask, then ORs in the new value.
 * 公共工作函数：为一个引脚设置模式、输出类型、速度和上下拉。
 *   mode  ：MODER 编码（0 输入，1 输出，2 AF，3 模拟），见文件开头的表
 *   flags ：GPIO_OD / GPIO_PULLUP / GPIO_PULLDOWN / GPIO_SPEED_HIGH（gpio.h）
 * 速度默认为中速（编码 1），除非给出 GPIO_SPEED_HIGH（编码 3）。
 * 每一行先用掩码清除该引脚的字段，再或上新值。
 */
static void gpio_cfg(GPIO_TypeDef *port, uint32_t pin, uint32_t mode, uint32_t flags)
{
    gpio_clock_enable(port);
    uint32_t p2 = pin * 2u;                     /* bit offset of 2-bit fields / 2 位字段的位偏移 */
    port->MODER   = (port->MODER   & ~(3u << p2)) | (mode << p2);
    port->OTYPER  = (port->OTYPER  & ~(1u << pin)) | ((flags & GPIO_OD) ? (1u << pin) : 0u);
    port->OSPEEDR = (port->OSPEEDR & ~(3u << p2)) | (((flags & GPIO_SPEED_HIGH) ? 3u : 1u) << p2);
    /* PULLUP wins if both pull flags are given (2 = pull-down) */
    /* 如果同时给出两个上下拉标志，以 PULLUP 为准（2 = 下拉） */
    uint32_t pupd = (flags & GPIO_PULLUP) ? 1u : (flags & GPIO_PULLDOWN) ? 2u : 0u;
    port->PUPDR   = (port->PUPDR   & ~(3u << p2)) | (pupd << p2);
}

/* Thin wrappers: output, input, analog (ADC pins; also lowest leakage for
 * unused pins). Analog mode ignores pulls, hence flags = 0.
 * 薄封装：输出、输入、模拟（用于 ADC 引脚；对未使用的引脚漏电也最小）。
 * 模拟模式忽略上下拉，因此 flags = 0。 */
void gpio_out(GPIO_TypeDef *port, uint32_t pin, uint32_t flags)  { gpio_cfg(port, pin, 1u, flags); }
void gpio_in(GPIO_TypeDef *port, uint32_t pin, uint32_t flags)   { gpio_cfg(port, pin, 0u, flags); }
void gpio_analog(GPIO_TypeDef *port, uint32_t pin)               { gpio_cfg(port, pin, 3u, 0u); }

/*
 * Put a pin in alternate-function mode and select AF number 'af' (0..15).
 * The mode is switched before the AF number is written; for an output-type
 * AF the pin may briefly drive the previous AF's signal (normally AF0).
 * 把引脚设为复用功能模式，并选择 AF 编号 'af'（0..15）。
 * 先切换模式，再写入 AF 编号；对于输出类的 AF，引脚可能会短暂输出之前那个
 * AF 的信号（通常是 AF0）。
 * HINT: for I2C pass GPIO_OD | GPIO_PULLUP; for fast SPI/I2S clocks add
 *       GPIO_SPEED_HIGH.
 * 提示：I2C 请传入 GPIO_OD | GPIO_PULLUP；高速 SPI/I2S 时钟请加上
 *       GPIO_SPEED_HIGH。
 */
void gpio_af(GPIO_TypeDef *port, uint32_t pin, uint32_t af, uint32_t flags)
{
    gpio_cfg(port, pin, 2u, flags);
    volatile uint32_t *afr = &port->AFR[pin >> 3];      /* AFR[0] pins 0-7, AFR[1] 8-15 / AFR[0] 对应引脚 0-7，AFR[1] 对应 8-15 */
    uint32_t sh = (pin & 7u) * 4u;                      /* 4-bit field per pin / 每引脚 4 位字段 */
    *afr = (*afr & ~(0xFu << sh)) | ((af & 0xFu) << sh);
}
