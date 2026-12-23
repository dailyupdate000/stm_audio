/* i2c.c -- see i2c.h
 * i2c.c —— 见 i2c.h
 *
 * Polled, blocking I2C1 master (STM32F4 "v1" I2C peripheral) at 400 kHz,
 * driven through the STM32Cube HAL (stm32f4xx_hal_i2c.c, blocking mode:
 * HAL_I2C_Master_Transmit / HAL_I2C_Mem_Write / HAL_I2C_Master_Receive /
 * HAL_I2C_IsDeviceReady).
 * Pins: PB8 = SCL, PB9 = SDA (AF4, open drain; the board has 4.7k pull-ups).
 * Devices on the bus: WM8960 codec (0x1A), the SSD1306/SH1106 OLED (0x3C)
 * and on the PCB the TUSB320 USB-C controller (0x60). The codec and the OLED
 * are only written; the TUSB320 is also read (i2c_read_reg, one byte).
 * 轮询式、阻塞的 I2C1 主机（STM32F4 "v1" I2C 外设），400 kHz，通过 STM32Cube HAL
 * 驱动（stm32f4xx_hal_i2c.c，阻塞模式：HAL_I2C_Master_Transmit / HAL_I2C_Mem_Write /
 * HAL_I2C_Master_Receive / HAL_I2C_IsDeviceReady）。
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
 * Timeouts: the HAL measures them with HAL_GetTick() (1 ms SysTick) from the
 * start of each call, so one timeout covers the whole transfer. It is
 * I2C_TIMEOUT_MS + the transfer time (~25 us per byte at 400 kHz): a stuck
 * flag is detected after about 2-3 ms, as with the old 2 ms per-flag limit.
 * Exception: each HAL call first waits up to 25 ms (I2C_TIMEOUT_BUSY_FLAG in
 * stm32f4xx_hal_i2c.c, fixed) for a busy bus to become free.
 * Return codes: 0 ok, -1 timeout / bus error (the peripheral is then reset),
 * -2 NACK.
 * 超时：HAL 从每次调用开始用 HAL_GetTick()（1 ms SysTick）计时，因此一个超时值
 * 覆盖整个传输。其值为 I2C_TIMEOUT_MS + 传输时间（400 kHz 下每字节约 25 us）：
 * 卡住的标志位大约 2-3 ms 后被发现，与以前每个标志 2 ms 的限制相当。
 * 例外：每次 HAL 调用都会先等待总线空闲，最长 25 ms（stm32f4xx_hal_i2c.c 中固定的
 * I2C_TIMEOUT_BUSY_FLAG）。
 * 返回码：0 成功，-1 超时 / 总线错误（随后会复位外设），-2 NACK。
 *
 * HINT: scope SCL/SDA. A NACK (-2) on the address byte means the device is
 * not powered, the address is wrong, or SDA/SCL are swapped. A timeout (-1)
 * usually means a line is stuck low (missing pull-up, or a slave mid-byte
 * after an MCU reset) -- bus_recover() handles the second case.
 * 提示：用示波器看 SCL/SDA。地址字节收到 NACK（-2）说明器件未上电、地址错误，
 * 或者 SDA/SCL 接反了。超时（-1）通常表示某条线被拉低卡住（缺少上拉电阻，
 * 或者 MCU 复位时从机正处于字节传输中途）——第二种情况由 bus_recover() 处理。
 * HINT: to move to I2C2/I2C3, change I2C1 / the RCC macros here and the AF
 * constant (I2C is AF4 on the F429 and F407 alike: DS9405 table 12, DS8626
 * table 9); PCLK1 is the clock for all three.
 * 提示：要改用 I2C2/I2C3，请修改这里的 I2C1 / RCC 宏和 AF 常量
 * （F429 和 F407 上 I2C 都是 AF4：DS9405 table 12，DS8626 table 9）；
 * 三者的时钟都是 PCLK1。
 */
#include "i2c.h"
#include "board.h"
#include "systime.h"

#define I2C_TIMEOUT_MS 2u           /* margin on top of the transfer time / 在传输时间之上的余量 */

static I2C_HandleTypeDef s_hi2c;    /* HAL handle (92 B) / HAL 句柄（92 字节） */
static uint32_t s_errors;

/* Timeout in ms for a transfer of n bytes (address included):
 * I2C_TIMEOUT_MS + n * 25 us, rounded up (40 bytes per ms at 400 kHz).
 * n 字节（含地址）传输的超时毫秒数：I2C_TIMEOUT_MS + n * 25 us，向上取整
 * （400 kHz 下每毫秒 40 字节）。 */
static uint32_t timeout_ms(uint32_t n) { return I2C_TIMEOUT_MS + (n + 39u) / 40u; }

/* One pin as GPIO or alternate function (mode = GPIO_MODE_xxx), medium speed
 * as before. GPIO port clocks are already on (board_init()).
 * 把一个引脚配置为 GPIO 或复用功能（mode = GPIO_MODE_xxx），与以前一样为中速。
 * GPIO 端口时钟已由 board_init() 打开。 */
static void pin_cfg(GPIO_TypeDef *port, uint16_t mask, uint32_t mode, uint32_t pull, uint32_t af)
{
    GPIO_InitTypeDef g = {0};
    g.Pin       = mask;
    g.Mode      = mode;
    g.Pull      = pull;
    g.Speed     = GPIO_SPEED_FREQ_MEDIUM;
    g.Alternate = af;
    HAL_GPIO_Init(port, &g);
}

#define SCL_PORT AB_GPIO_PORT(PIN_I2C1_SCL)
#define SCL_MASK AB_GPIO_MASK(PIN_I2C1_SCL)
#define SDA_PORT AB_GPIO_PORT(PIN_I2C1_SDA)
#define SDA_MASK AB_GPIO_MASK(PIN_I2C1_SDA)

/* If a device holds SDA low (reset in the middle of a transfer), clock SCL
 * until it lets go, then generate a STOP. I2C spec section 3.1.16.
 * 如果某个器件把 SDA 拉低不放（在传输中途发生了复位），就不断输出 SCL 时钟
 * 直到它释放，然后产生一个 STOP。见 I2C 规范 3.1.16 节。 */
/* Done by bit-banging the pins as GPIO with HAL_GPIO calls (~100 kHz);
 * i2c_init() hands them back to the peripheral afterwards. SCL is set high
 * in ODR before it becomes an output, so the switch causes no low glitch.
 * 通过 HAL_GPIO 调用把引脚当作 GPIO 进行软件模拟（bit-banging，约 100 kHz）来完成；
 * 之后由 i2c_init() 把引脚交还给外设。SCL 在切换为输出之前先在 ODR 中置高，
 * 因此切换时不会出现低电平毛刺。 */
static void bus_recover(void)
{
    HAL_GPIO_WritePin(SCL_PORT, SCL_MASK, GPIO_PIN_SET);
    pin_cfg(SCL_PORT, SCL_MASK, GPIO_MODE_OUTPUT_OD, GPIO_NOPULL, 0u);
    pin_cfg(SDA_PORT, SDA_MASK, GPIO_MODE_INPUT, GPIO_PULLUP, 0u);
    for (int i = 0; i < 9 && HAL_GPIO_ReadPin(SDA_PORT, SDA_MASK) == GPIO_PIN_RESET; i++) {  /* max 9 clocks: 8 data + ACK / 最多 9 个时钟：8 个数据位 + ACK */
        HAL_GPIO_WritePin(SCL_PORT, SCL_MASK, GPIO_PIN_RESET); delay_us(5);
        HAL_GPIO_WritePin(SCL_PORT, SCL_MASK, GPIO_PIN_SET);   delay_us(5);
    }
    /* STOP condition = SDA rising while SCL is high
     * STOP 条件 = SCL 为高时 SDA 出现上升沿 */
    HAL_GPIO_WritePin(SDA_PORT, SDA_MASK, GPIO_PIN_RESET);
    pin_cfg(SDA_PORT, SDA_MASK, GPIO_MODE_OUTPUT_OD, GPIO_NOPULL, 0u);
    delay_us(5);
    HAL_GPIO_WritePin(SCL_PORT, SCL_MASK, GPIO_PIN_SET);   delay_us(5);
    HAL_GPIO_WritePin(SDA_PORT, SDA_MASK, GPIO_PIN_SET);   delay_us(5);
}

/* Recover the bus, reset and configure I2C1. Also called after a timeout.
 * 恢复总线，复位并配置 I2C1。超时后也会调用。 */
void i2c_init(void)
{
    bus_recover();
    __HAL_RCC_I2C1_CLK_ENABLE();
    __HAL_RCC_I2C1_FORCE_RESET();                   /* pulse the peripheral reset: clears a */
    __HAL_RCC_I2C1_RELEASE_RESET();                 /* BUSY flag left over from a stuck bus / 对外设复位产生一个脉冲：清除总线卡死遗留的 BUSY 标志 */
    pin_cfg(SCL_PORT, SCL_MASK, GPIO_MODE_AF_OD, GPIO_PULLUP, GPIO_AF4_I2C1);
    pin_cfg(SDA_PORT, SDA_MASK, GPIO_MODE_AF_OD, GPIO_PULLUP, GPIO_AF4_I2C1);

    /* HAL_I2C_Init takes PCLK1 from HAL_RCC_GetPCLK1Freq() (42 MHz) and sets
     * the same registers as before: CR2.FREQ = 42, TRISE = 42 * 300 / 1000 + 1
     * = 13 (300 ns max rise time), CCR = F/S | DUTY=0 | ((42 MHz - 1) /
     * (3 * 400 kHz) + 1) = 35 -> Thigh = 35, Tlow = 70 PCLK1 cycles, SCL
     * period 105 cycles = 2.5 us = 400 kHz. It also pulses CR1.SWRST.
     * HAL_I2C_Init 从 HAL_RCC_GetPCLK1Freq()（42 MHz）取得 PCLK1，并设置与以前相同
     * 的寄存器：CR2.FREQ = 42，TRISE = 42 * 300 / 1000 + 1 = 13（最大上升时间
     * 300 ns），CCR = F/S | DUTY=0 | ((42 MHz - 1) / (3 * 400 kHz) + 1) = 35 ->
     * Thigh = 35、Tlow = 70 个 PCLK1 周期，SCL 周期 105 个周期 = 2.5 us = 400 kHz。
     * 它还会对 CR1.SWRST 产生一个脉冲。 */
    s_hi2c.Instance             = I2C1;
    s_hi2c.Init.ClockSpeed      = 400000u;
    s_hi2c.Init.DutyCycle       = I2C_DUTYCYCLE_2;
    s_hi2c.Init.OwnAddress1     = 0u;
    s_hi2c.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    s_hi2c.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    s_hi2c.Init.OwnAddress2     = 0u;
    s_hi2c.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    s_hi2c.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;
    (void)HAL_I2C_Init(&s_hi2c);                    /* fails only if PCLK1 < 4 MHz / 只有 PCLK1 < 4 MHz 时才会失败 */
}

/* HAL status -> driver code. HAL_BUSY (bus stayed busy for 25 ms) returns
 * before ErrorCode is reset, so it must not look at ErrorCode.
 * HAL 状态 -> 驱动返回码。HAL_BUSY（总线持续忙 25 ms）在 ErrorCode 被清零之前
 * 就返回，因此不能查看 ErrorCode。 */
static int hal_code(HAL_StatusTypeDef st)
{
    if (st == HAL_OK) return 0;
    if (st != HAL_BUSY && (HAL_I2C_GetError(&s_hi2c) & HAL_I2C_ERROR_AF)) return -2;   /* NACK */
    return -1;
}

/* Error exit: count it; after a timeout reset the peripheral (the HAL has
 * already sent STOP after a NACK).
 * 出错退出：计数；超时后复位外设（NACK 之后 HAL 已经发出了 STOP）。 */
static int fail(int code)
{
    s_errors++;
    if (code == -1) i2c_init();                     /* timeout: reset the peripheral / 超时：复位外设 */
    return code;
}

/* One write transaction: START, addr, prefix bytes, data bytes, STOP.
 * prefix lets callers send a register/control byte in front of a buffer
 * without copying (OLED: 0x00/0x40 control byte; WM8960: the 2-byte word).
 * The bytes on the bus are the same as before: a 1- or 2-byte prefix plus
 * data is sent with HAL_I2C_Mem_Write (8- or 16-bit "memory address", MSB
 * first = prefix[0] first), a lone prefix or lone data with
 * HAL_I2C_Master_Transmit.
 * Blocking: ~25 us per byte at 400 kHz (a 128-byte OLED page is ~3 ms).
 * Note: needs at least one byte in total, and at most 2 prefix bytes.
 * 一次写事务：START、地址、前缀字节、数据字节、STOP。
 * prefix 让调用者无需复制就能在缓冲区前面发送一个寄存器/控制字节
 * （OLED：0x00/0x40 控制字节；WM8960：2 字节的字）。总线上的字节与以前相同：
 * 1 或 2 字节前缀加数据用 HAL_I2C_Mem_Write 发送（8 位或 16 位"存储器地址"，
 * 高字节在前 = prefix[0] 在前），单独的前缀或单独的数据用 HAL_I2C_Master_Transmit。
 * 阻塞：400 kHz 下每字节约 25 us（一个 128 字节的 OLED 页约 3 ms）。
 * 注意：总共至少需要一个字节，且前缀最多 2 个字节。 */
int i2c_write(uint8_t addr7, const uint8_t *prefix, uint32_t nprefix, const uint8_t *data, uint32_t n)
{
    HAL_StatusTypeDef st;
    uint16_t dev = (uint16_t)(addr7 << 1);
    uint32_t t = timeout_ms(1u + nprefix + n);
    if (nprefix > 2u || nprefix + n == 0u || n > 0xFFFFu) return fail(-1);   /* not supported / 不支持 */
    if (n == 0u)
        st = HAL_I2C_Master_Transmit(&s_hi2c, dev, (uint8_t *)prefix, (uint16_t)nprefix, t);
    else if (nprefix == 0u)
        st = HAL_I2C_Master_Transmit(&s_hi2c, dev, (uint8_t *)data, (uint16_t)n, t);
    else if (nprefix == 1u)
        st = HAL_I2C_Mem_Write(&s_hi2c, dev, prefix[0], I2C_MEMADD_SIZE_8BIT, (uint8_t *)data, (uint16_t)n, t);
    else
        st = HAL_I2C_Mem_Write(&s_hi2c, dev, (uint16_t)((prefix[0] << 8) | prefix[1]), I2C_MEMADD_SIZE_16BIT,
                               (uint8_t *)data, (uint16_t)n, t);
    int r = hal_code(st);
    return r ? fail(r) : 0;
}

/* Address-only transaction: 0 if a device ACKs addr7 (console "i2c" bus scan).
 * HAL_I2C_IsDeviceReady with one trial: START, addr+W, STOP. On a NACK it
 * returns HAL_ERROR without an error code; a timeout sets
 * HAL_I2C_ERROR_TIMEOUT. As before, a probe is not counted as an error and
 * does not reset the peripheral.
 * 只发地址的事务：如果有器件对 addr7 回 ACK 则返回 0（用于控制台 "i2c" 总线扫描）。
 * HAL_I2C_IsDeviceReady 只尝试一次：START、addr+W、STOP。NACK 时返回 HAL_ERROR
 * 且不设错误码；超时会设置 HAL_I2C_ERROR_TIMEOUT。与以前一样，探测不计入错误，
 * 也不复位外设。 */
int i2c_probe(uint8_t addr7)
{
    HAL_StatusTypeDef st = HAL_I2C_IsDeviceReady(&s_hi2c, (uint16_t)(addr7 << 1), 1u, timeout_ms(1u));
    if (st == HAL_OK) return 0;
    if (st == HAL_ERROR && !(HAL_I2C_GetError(&s_hi2c) & HAL_I2C_ERROR_TIMEOUT)) return -2;   /* NACK */
    return -1;
}

/* One register of a device with an 8-bit register address (TUSB320):
 *   S addr+W reg P   S addr+R [byte] NACK P
 * Same bus sequence as before: HAL_I2C_Master_Transmit (ends with STOP), then
 * HAL_I2C_Master_Receive of one byte (the HAL waits for the bus to be free
 * first). A STOP in between (instead of the repeated START that
 * HAL_I2C_Mem_Read would send) is fine: the TUSB320 keeps the register
 * address (TUSB320 datasheet 7.5, p. 16).
 * The HAL receives a single byte the RM0090 27.3.3 way ("Closing the
 * communication", p. 844: ACK off before ADDR is cleared, STOP right after),
 * but unlike the old code it does not disable interrupts between clearing
 * ADDR and setting STOP. If an interrupt longer than one byte time (~22 us)
 * hits exactly there, the master clocks in one extra byte; *val is still the
 * right (first) byte, and the extra byte left in DR is flushed before the
 * next read below.
 * 读取 8 位寄存器地址器件（TUSB320）的一个寄存器：
 *   S addr+W reg P   S addr+R [byte] NACK P
 * 总线时序与以前相同：HAL_I2C_Master_Transmit（以 STOP 结束），然后
 * HAL_I2C_Master_Receive 读一个字节（HAL 会先等待总线空闲）。中间用 STOP
 * （而不是 HAL_I2C_Mem_Read 会发出的重复 START）没有问题：TUSB320 会保持寄存器
 * 地址（TUSB320 数据手册 7.5，p. 16）。
 * HAL 按 RM0090 27.3.3（"Closing the communication"，p. 844）的方式接收单个字节
 * （清除 ADDR 之前关闭 ACK，紧接着发 STOP），但与旧代码不同，它在清除 ADDR 与
 * 设置 STOP 之间不关中断。如果恰好在此处来了一个长于一个字节时间（约 22 us）的
 * 中断，主机会多收一个字节；*val 仍是正确的（第一个）字节，残留在 DR 中的多余
 * 字节会在下一次读取之前被清掉（见下）。 */
int i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *val)
{
    uint16_t dev = (uint16_t)(addr7 << 1);
    int r = hal_code(HAL_I2C_Master_Transmit(&s_hi2c, dev, &reg, 1u, timeout_ms(2u)));
    if (r) return fail(r);
    /* Flush a stale byte (see above). The HAL has no flush API for the F4
     * I2C (I2C_Flush_DR is static), so DR is read through the handle.
     * 清掉残留字节（见上）。F4 I2C 的 HAL 没有公开的清空 API（I2C_Flush_DR 是
     * static 函数），因此通过句柄读取 DR。 */
    if (__HAL_I2C_GET_FLAG(&s_hi2c, I2C_FLAG_RXNE)) (void)READ_REG(s_hi2c.Instance->DR);
    r = hal_code(HAL_I2C_Master_Receive(&s_hi2c, dev, val, 1u, timeout_ms(2u)));
    return r ? fail(r) : 0;
}

/* Errors since boot (NACKs + timeouts); shown on the UI status screen.
 * 开机以来的错误数（NACK + 超时）；显示在 UI 状态界面上。 */
uint32_t i2c_error_count(void) { return s_errors; }
