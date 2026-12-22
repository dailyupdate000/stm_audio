/* i2c.c -- see i2c.h
 * i2c.c —— 见 i2c.h
 *
 * Polled, blocking I2C1 master (STM32F4 "v1" I2C peripheral) at 400 kHz.
 * Pins: PB8 = SCL, PB9 = SDA (AF4, open drain; the board has 4.7k pull-ups).
 * Devices on the bus: WM8960 codec (0x1A), the SSD1306/SH1106 OLED (0x3C)
 * and on the PCB the TUSB320 USB-C controller (0x60). The codec and the OLED
 * are only written; the TUSB320 is also read (i2c_read_reg, one byte).
 * 轮询式、阻塞的 I2C1 主机（STM32F4 "v1" I2C 外设），400 kHz。
 * 引脚：PB8 = SCL，PB9 = SDA（AF4，开漏；板上有 4.7k 上拉电阻）。
 * 总线上的器件：WM8960 编解码器（0x1A）、SSD1306/SH1106 OLED（0x3C），
 * 以及 PCB 上的 TUSB320 USB-C 控制器（0x60）。编解码器和 OLED 只写不读；
 * TUSB320 还会被读取（i2c_read_reg，一个字节）。
 *
 * Call context: main loop only. No interrupts or DMA are used, and nothing
 * here is re-entrant -- never call i2c_write() from an ISR.
 * 调用上下文：只在主循环中。不使用中断或 DMA，这里的函数都不可重入——
 * 绝不能在 ISR 中调用 i2c_write()。
 *
 * Every wait is bounded by I2C_TIMEOUT_US, measured with the DWT cycle
 * counter (enabled by systime_init(), so board_init() must run first).
 * Return codes: 0 ok, -1 timeout (the peripheral is then reset), -2 NACK.
 * 每次等待都受 I2C_TIMEOUT_US 限制，用 DWT 周期计数器计时（由 systime_init()
 * 使能，因此必须先运行 board_init()）。
 * 返回码：0 成功，-1 超时（随后会复位外设），-2 NACK。
 *
 * HINT: scope SCL/SDA. A NACK (-2) on the address byte means the device is
 * not powered, the address is wrong, or SDA/SCL are swapped. A timeout (-1)
 * usually means a line is stuck low (missing pull-up, or a slave mid-byte
 * after an MCU reset) -- bus_recover() handles the second case.
 * 提示：用示波器看 SCL/SDA。地址字节收到 NACK（-2）说明器件未上电、地址错误，
 * 或者 SDA/SCL 接反了。超时（-1）通常表示某条线被拉低卡住（缺少上拉电阻，
 * 或者 MCU 复位时从机正处于字节传输中途）——第二种情况由 bus_recover() 处理。
 * HINT: to move to I2C2/I2C3, change I2C1/RCC bits here and the AF number
 * (I2C is AF4 on the F429 and F407 alike: DS9405 table 12, DS8626 table 9);
 * PCLK1 is the clock for all three.
 * 提示：要改用 I2C2/I2C3，请修改这里的 I2C1/RCC 位和 AF 编号
 * （F429 和 F407 上 I2C 都是 AF4：DS9405 table 12，DS8626 table 9）；
 * 三者的时钟都是 PCLK1。
 */
#include "i2c.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"

#define I2C_TIMEOUT_US 2000u        /* per flag; one byte at 400 kHz takes ~23 us / 每个标志位；400 kHz 下一个字节约需 23 us */

static uint32_t s_errors;

/* If a device holds SDA low (reset in the middle of a transfer), clock SCL
 * until it lets go, then generate a STOP. I2C spec section 3.1.16.
 * 如果某个器件把 SDA 拉低不放（在传输中途发生了复位），就不断输出 SCL 时钟
 * 直到它释放，然后产生一个 STOP。见 I2C 规范 3.1.16 节。 */
/* Done by bit-banging the pins as GPIO (~100 kHz); i2c_init() hands them
 * back to the peripheral afterwards.
 * 通过把引脚当作 GPIO 进行软件模拟（bit-banging，约 100 kHz）来完成；
 * 之后由 i2c_init() 把引脚交还给外设。 */
static void bus_recover(void)
{
    gpio_out(PIN_I2C1_SCL, GPIO_OD);
    gpio_in(PIN_I2C1_SDA, GPIO_PULLUP);
    for (int i = 0; i < 9 && !gpio_read(PIN_I2C1_SDA); i++) {      /* max 9 clocks: 8 data + ACK / 最多 9 个时钟：8 个数据位 + ACK */
        gpio_write(PIN_I2C1_SCL, 0); delay_us(5);
        gpio_write(PIN_I2C1_SCL, 1); delay_us(5);
    }
    /* STOP condition = SDA rising while SCL is high
     * STOP 条件 = SCL 为高时 SDA 出现上升沿 */
    gpio_out(PIN_I2C1_SDA, GPIO_OD);
    gpio_write(PIN_I2C1_SDA, 0); delay_us(5);
    gpio_write(PIN_I2C1_SCL, 1); delay_us(5);
    gpio_write(PIN_I2C1_SDA, 1); delay_us(5);
}

/* Recover the bus, reset and configure I2C1. Also called after a timeout.
 * 恢复总线，复位并配置 I2C1。超时后也会调用。 */
void i2c_init(void)
{
    bus_recover();
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    RCC->APB1RSTR |= RCC_APB1RSTR_I2C1RST;          /* pulse the peripheral reset: clears a */
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;         /* BUSY flag left over from a stuck bus / 对外设复位产生一个脉冲：清除总线卡死遗留的 BUSY 标志 */
    gpio_af(PIN_I2C1_SCL, 4, GPIO_OD | GPIO_PULLUP);
    gpio_af(PIN_I2C1_SDA, 4, GPIO_OD | GPIO_PULLUP);

    I2C1->CR1 = 0;                                          /* PE=0 while timing is set / 设置时序时 PE=0 */
    I2C1->CR2 = PCLK1_HZ / 1000000u;                       /* FREQ = 42 */
    /* CCR: F/S=1 (fast mode), DUTY=0 -> Thigh = CCR, Tlow = 2*CCR (in PCLK1 cycles).
     * CCR = 42 MHz / (3 * 400 kHz) = 35 -> SCL period 105 cycles = 2.5 us.
     * CCR：F/S=1（快速模式），DUTY=0 -> Thigh = CCR，Tlow = 2*CCR（单位为 PCLK1 周期）。
     * CCR = 42 MHz / (3 * 400 kHz) = 35 -> SCL 周期 105 个时钟周期 = 2.5 us。 */
    I2C1->CCR = I2C_CCR_FS | (PCLK1_HZ / (3u * 400000u));  /* fast mode, duty 2:1 -> 400 kHz / 快速模式，占空比 2:1 -> 400 kHz */
    I2C1->TRISE = (PCLK1_HZ / 1000000u) * 300u / 1000u + 1u;   /* 300 ns max rise time / 最大上升时间 300 ns */
    I2C1->CR1 = I2C_CR1_PE;
}

/* Spin until (*reg & mask) is set. Returns -2 at once if the slave NACKed
 * (SR1.AF), -1 after I2C_TIMEOUT_US.
 * 忙等直到 (*reg & mask) 置位。如果从机回 NACK（SR1.AF）立即返回 -2，
 * 超过 I2C_TIMEOUT_US 返回 -1。 */
static int wait_flag(volatile uint32_t *reg, uint32_t mask)
{
    uint32_t t0 = DWT->CYCCNT, lim = I2C_TIMEOUT_US * (HCLK_HZ / 1000000u);
    while (!(*reg & mask)) {
        if (I2C1->SR1 & I2C_SR1_AF) return -2;                /* NACK */
        if ((uint32_t)(DWT->CYCCNT - t0) > lim) return -1;
    }
    return 0;
}

/* Error exit: clear the NACK flag, release the bus with STOP, count it.
 * 出错退出：清除 NACK 标志，用 STOP 释放总线，并计数。 */
static int fail(int code)
{
    I2C1->SR1 &= ~I2C_SR1_AF;                                 /* AF is cleared by writing 0 / 写 0 清除 AF */
    I2C1->CR1 |= I2C_CR1_STOP;
    s_errors++;
    if (code == -1) i2c_init();                               /* timeout: reset the peripheral / 超时：复位外设 */
    return code;
}

/* START, then the 7-bit address with R/W = 0 (write).
 * SB is cleared by reading SR1 (done in wait_flag) + writing DR;
 * ADDR is cleared by reading SR1 then SR2.
 * 发送 START，然后发送 R/W = 0（写）的 7 位地址。
 * SB 通过读 SR1（在 wait_flag 中完成）+ 写 DR 来清除；
 * ADDR 通过先读 SR1 再读 SR2 来清除。 */
static int start_addr(uint8_t addr7)
{
    int r;
    I2C1->CR1 |= I2C_CR1_START;
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_SB))) return r;
    I2C1->DR = (uint32_t)addr7 << 1;
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_ADDR))) return r;
    (void)I2C1->SR2;                                          /* clears ADDR / 清除 ADDR */
    return 0;
}

/* Queue one data byte as soon as the transmit register is empty (TXE).
 * 一旦发送寄存器为空（TXE）就放入一个数据字节。 */
static int put(uint8_t b)
{
    int r = wait_flag(&I2C1->SR1, I2C_SR1_TXE);
    if (!r) I2C1->DR = b;
    return r;
}

/* One write transaction: START, addr, prefix bytes, data bytes, STOP.
 * prefix lets callers send a register/control byte in front of a buffer
 * without copying (OLED: 0x00/0x40 control byte; WM8960: the 2-byte word).
 * Blocking: ~25 us per byte at 400 kHz (a 128-byte OLED page is ~3 ms).
 * Note: needs at least one byte in total, otherwise BTF never sets (timeout).
 * 一次写事务：START、地址、前缀字节、数据字节、STOP。
 * prefix 让调用者无需复制就能在缓冲区前面发送一个寄存器/控制字节
 * （OLED：0x00/0x40 控制字节；WM8960：2 字节的字）。
 * 阻塞：400 kHz 下每字节约 25 us（一个 128 字节的 OLED 页约 3 ms）。
 * 注意：总共至少需要一个字节，否则 BTF 永远不会置位（导致超时）。 */
int i2c_write(uint8_t addr7, const uint8_t *prefix, uint32_t nprefix, const uint8_t *data, uint32_t n)
{
    int r;
    if ((r = start_addr(addr7))) return fail(r);
    for (uint32_t i = 0; i < nprefix; i++) if ((r = put(prefix[i]))) return fail(r);
    for (uint32_t i = 0; i < n; i++)       if ((r = put(data[i])))   return fail(r);
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_BTF))) return fail(r);   /* last byte sent / 最后一个字节已发送 */
    I2C1->CR1 |= I2C_CR1_STOP;
    return 0;
}

/* Address-only transaction: 0 if a device ACKs addr7 (console "i2c" bus scan).
 * 只发地址的事务：如果有器件对 addr7 回 ACK 则返回 0（用于控制台 "i2c" 总线扫描）。 */
int i2c_probe(uint8_t addr7)
{
    int r = start_addr(addr7);
    if (r) { I2C1->SR1 &= ~I2C_SR1_AF; I2C1->CR1 |= I2C_CR1_STOP; return r; }
    I2C1->CR1 |= I2C_CR1_STOP;
    return 0;
}

/* One register of a device with an 8-bit register address (TUSB320):
 *   S addr+W reg P   S addr+R [byte] NACK P
 * A single byte is received the special way of the F4 I2C (RM0090 27.3.3
 * "Closing the communication", p. 844): ACK off BEFORE ADDR is cleared,
 * STOP right after, then wait for RXNE. A STOP in between (instead of a
 * repeated START) is fine: the TUSB320 keeps the register address
 * (TUSB320 datasheet 7.5, p. 16).
 * 读取 8 位寄存器地址器件（TUSB320）的一个寄存器：
 *   S addr+W reg P   S addr+R [byte] NACK P
 * 单个字节要按 F4 I2C 的特殊方式接收（RM0090 27.3.3 "Closing the communication"，
 * p. 844）：在清除 ADDR 之前（BEFORE）关闭 ACK，紧接着发 STOP，然后等待 RXNE。
 * 中间用 STOP（而不是重复 START）没有问题：TUSB320 会保持寄存器地址
 * （TUSB320 数据手册 7.5，p. 16）。 */
int i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *val)
{
    int r;
    if ((r = start_addr(addr7))) return fail(r);
    if ((r = put(reg))) return fail(r);
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_BTF))) return fail(r);
    I2C1->CR1 |= I2C_CR1_STOP;
    uint32_t t0 = DWT->CYCCNT, lim = I2C_TIMEOUT_US * (HCLK_HZ / 1000000u);
    while (I2C1->CR1 & I2C_CR1_STOP)                         /* hardware clears STOP once sent / STOP 发出后由硬件清除 */
        if ((uint32_t)(DWT->CYCCNT - t0) > lim) return fail(-1);

    I2C1->CR1 |= I2C_CR1_START;
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_SB))) return fail(r);
    I2C1->DR = ((uint32_t)addr7 << 1) | 1u;                  /* R/W = 1: read / R/W = 1：读 */
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_ADDR))) return fail(r);
    I2C1->CR1 &= ~I2C_CR1_ACK;                               /* NACK the one byte / 对这一个字节回 NACK */
    __disable_irq();                                         /* ADDR clear + STOP back to back / 清除 ADDR 和发 STOP 必须紧挨着 */
    (void)I2C1->SR2;                                         /* clears ADDR: reception starts / 清除 ADDR：开始接收 */
    I2C1->CR1 |= I2C_CR1_STOP;
    __enable_irq();
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_RXNE))) return fail(r);
    *val = (uint8_t)I2C1->DR;
    return 0;
}

/* Errors since boot (NACKs + timeouts); shown on the UI status screen.
 * 开机以来的错误数（NACK + 超时）；显示在 UI 状态界面上。 */
uint32_t i2c_error_count(void) { return s_errors; }
