/* i2c.c -- see i2c.h
 *
 * Polled, blocking I2C1 master (STM32F4 "v1" I2C peripheral) at 400 kHz.
 * Pins: PB8 = SCL, PB9 = SDA (AF4, open drain; the board has 4.7k pull-ups).
 * Devices on the bus: WM8960 codec (0x1A), the SSD1306/SH1106 OLED (0x3C)
 * and on the PCB the TUSB320 USB-C controller (0x60). The codec and the OLED
 * are only written; the TUSB320 is also read (i2c_read_reg, one byte).
 *
 * Call context: main loop only. No interrupts or DMA are used, and nothing
 * here is re-entrant -- never call i2c_write() from an ISR.
 *
 * Every wait is bounded by I2C_TIMEOUT_US, measured with the DWT cycle
 * counter (enabled by systime_init(), so board_init() must run first).
 * Return codes: 0 ok, -1 timeout (the peripheral is then reset), -2 NACK.
 *
 * HINT: scope SCL/SDA. A NACK (-2) on the address byte means the device is
 * not powered, the address is wrong, or SDA/SCL are swapped. A timeout (-1)
 * usually means a line is stuck low (missing pull-up, or a slave mid-byte
 * after an MCU reset) -- bus_recover() handles the second case.
 * HINT: to move to I2C2/I2C3, change I2C1/RCC bits here and the AF number
 * (I2C is AF4 on the F429 and F407 alike: DS9405 table 12, DS8626 table 9);
 * PCLK1 is the clock for all three.
 */
#include "i2c.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"

#define I2C_TIMEOUT_US 2000u        /* per flag; one byte at 400 kHz takes ~23 us */

static uint32_t s_errors;

/* If a device holds SDA low (reset in the middle of a transfer), clock SCL
 * until it lets go, then generate a STOP. I2C spec section 3.1.16. */
/* Done by bit-banging the pins as GPIO (~100 kHz); i2c_init() hands them
 * back to the peripheral afterwards. */
static void bus_recover(void)
{
    gpio_out(PIN_I2C1_SCL, GPIO_OD);
    gpio_in(PIN_I2C1_SDA, GPIO_PULLUP);
    for (int i = 0; i < 9 && !gpio_read(PIN_I2C1_SDA); i++) {      /* max 9 clocks: 8 data + ACK */
        gpio_write(PIN_I2C1_SCL, 0); delay_us(5);
        gpio_write(PIN_I2C1_SCL, 1); delay_us(5);
    }
    /* STOP condition = SDA rising while SCL is high */
    gpio_out(PIN_I2C1_SDA, GPIO_OD);
    gpio_write(PIN_I2C1_SDA, 0); delay_us(5);
    gpio_write(PIN_I2C1_SCL, 1); delay_us(5);
    gpio_write(PIN_I2C1_SDA, 1); delay_us(5);
}

/* Recover the bus, reset and configure I2C1. Also called after a timeout. */
void i2c_init(void)
{
    bus_recover();
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    RCC->APB1RSTR |= RCC_APB1RSTR_I2C1RST;          /* pulse the peripheral reset: clears a */
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;         /* BUSY flag left over from a stuck bus  */
    gpio_af(PIN_I2C1_SCL, 4, GPIO_OD | GPIO_PULLUP);
    gpio_af(PIN_I2C1_SDA, 4, GPIO_OD | GPIO_PULLUP);

    I2C1->CR1 = 0;                                          /* PE=0 while timing is set */
    I2C1->CR2 = PCLK1_HZ / 1000000u;                       /* FREQ = 42 */
    /* CCR: F/S=1 (fast mode), DUTY=0 -> Thigh = CCR, Tlow = 2*CCR (in PCLK1 cycles).
     * CCR = 42 MHz / (3 * 400 kHz) = 35 -> SCL period 105 cycles = 2.5 us. */
    I2C1->CCR = I2C_CCR_FS | (PCLK1_HZ / (3u * 400000u));  /* fast mode, duty 2:1 -> 400 kHz */
    I2C1->TRISE = (PCLK1_HZ / 1000000u) * 300u / 1000u + 1u;   /* 300 ns max rise time */
    I2C1->CR1 = I2C_CR1_PE;
}

/* Spin until (*reg & mask) is set. Returns -2 at once if the slave NACKed
 * (SR1.AF), -1 after I2C_TIMEOUT_US. */
static int wait_flag(volatile uint32_t *reg, uint32_t mask)
{
    uint32_t t0 = DWT->CYCCNT, lim = I2C_TIMEOUT_US * (HCLK_HZ / 1000000u);
    while (!(*reg & mask)) {
        if (I2C1->SR1 & I2C_SR1_AF) return -2;                /* NACK */
        if ((uint32_t)(DWT->CYCCNT - t0) > lim) return -1;
    }
    return 0;
}

/* Error exit: clear the NACK flag, release the bus with STOP, count it. */
static int fail(int code)
{
    I2C1->SR1 &= ~I2C_SR1_AF;                                 /* AF is cleared by writing 0 */
    I2C1->CR1 |= I2C_CR1_STOP;
    s_errors++;
    if (code == -1) i2c_init();                               /* timeout: reset the peripheral */
    return code;
}

/* START, then the 7-bit address with R/W = 0 (write).
 * SB is cleared by reading SR1 (done in wait_flag) + writing DR;
 * ADDR is cleared by reading SR1 then SR2. */
static int start_addr(uint8_t addr7)
{
    int r;
    I2C1->CR1 |= I2C_CR1_START;
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_SB))) return r;
    I2C1->DR = (uint32_t)addr7 << 1;
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_ADDR))) return r;
    (void)I2C1->SR2;                                          /* clears ADDR */
    return 0;
}

/* Queue one data byte as soon as the transmit register is empty (TXE). */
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
 * Note: needs at least one byte in total, otherwise BTF never sets (timeout). */
int i2c_write(uint8_t addr7, const uint8_t *prefix, uint32_t nprefix, const uint8_t *data, uint32_t n)
{
    int r;
    if ((r = start_addr(addr7))) return fail(r);
    for (uint32_t i = 0; i < nprefix; i++) if ((r = put(prefix[i]))) return fail(r);
    for (uint32_t i = 0; i < n; i++)       if ((r = put(data[i])))   return fail(r);
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_BTF))) return fail(r);   /* last byte sent */
    I2C1->CR1 |= I2C_CR1_STOP;
    return 0;
}

/* Address-only transaction: 0 if a device ACKs addr7 (console "i2c" bus scan). */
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
 * (TUSB320 datasheet 7.5, p. 16). */
int i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *val)
{
    int r;
    if ((r = start_addr(addr7))) return fail(r);
    if ((r = put(reg))) return fail(r);
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_BTF))) return fail(r);
    I2C1->CR1 |= I2C_CR1_STOP;
    uint32_t t0 = DWT->CYCCNT, lim = I2C_TIMEOUT_US * (HCLK_HZ / 1000000u);
    while (I2C1->CR1 & I2C_CR1_STOP)                         /* hardware clears STOP once sent */
        if ((uint32_t)(DWT->CYCCNT - t0) > lim) return fail(-1);

    I2C1->CR1 |= I2C_CR1_START;
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_SB))) return fail(r);
    I2C1->DR = ((uint32_t)addr7 << 1) | 1u;                  /* R/W = 1: read */
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_ADDR))) return fail(r);
    I2C1->CR1 &= ~I2C_CR1_ACK;                               /* NACK the one byte */
    __disable_irq();                                         /* ADDR clear + STOP back to back */
    (void)I2C1->SR2;                                         /* clears ADDR: reception starts */
    I2C1->CR1 |= I2C_CR1_STOP;
    __enable_irq();
    if ((r = wait_flag(&I2C1->SR1, I2C_SR1_RXNE))) return fail(r);
    *val = (uint8_t)I2C1->DR;
    return 0;
}

/* Errors since boot (NACKs + timeouts); shown on the UI status screen. */
uint32_t i2c_error_count(void) { return s_errors; }
