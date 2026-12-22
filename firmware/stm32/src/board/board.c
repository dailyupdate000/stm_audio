/* board.c -- clocks, time base, debug UART, and parking of on-board parts.
 * board.c —— 时钟、时基、调试 UART，以及让板载器件进入闲置状态。
 *
 * board_init() is the very first call in main(), before any driver init.
 * Order matters:
 *   1. clock_init()   HSE 8 MHz -> PLL -> SYSCLK 168 MHz, APB1 42 MHz, APB2 84 MHz
 *                     (constants in board.h). Every baud rate / timer / SPI
 *                     divider in the drivers assumes these values.
 *   2. systime_init() SysTick 1 ms tick (millis()) + DWT cycle counter
 *                     (delay_us(), and the I2C driver's timeouts use DWT->CYCCNT).
 *   3. NVIC grouping  so the numeric priorities used by the drivers are all
 *                     pre-emption levels (0 = most urgent); then the SD
 *                     card-detect pull-up (so sd_present() is valid early).
 *   4. DISC1 only:    silence on-board chips that share our pins, and keep
 *                     the micro-USB VBUS switch off (USB device mode).
 *   5. debug_init()   USART1 log output; LOGI/LOGE work only after this.
 *
 * board_init() 是 main() 中的第一个调用，在任何驱动初始化之前。顺序很重要：
 *   1. clock_init()：HSE 8 MHz -> PLL -> SYSCLK 168 MHz，APB1 42 MHz，APB2 84 MHz
 *      （常量在 board.h 中）。驱动中所有波特率 / 定时器 / SPI 分频都假定是这些值。
 *   2. systime_init()：SysTick 1 ms 节拍（millis()）+ DWT 周期计数器
 *      （delay_us() 以及 I2C 驱动的超时都使用 DWT->CYCCNT）。
 *   3. NVIC 分组：使驱动使用的数字优先级全部为抢占级别（0 = 最紧急）；
 *      然后设置 SD 卡检测上拉（使 sd_present() 尽早有效）。
 *   4. 仅 DISC1：让与我们共用引脚的板载芯片保持静默，并保持 micro-USB 的 VBUS 开关关闭
 *      （USB 设备模式）。
 *   5. debug_init()：USART1 日志输出；只有在此之后 LOGI/LOGE 才能工作。
 *
 * Interrupt priorities used elsewhere (lower number pre-empts higher):
 *   1 I2S TX DMA, 2 I2S RX DMA (drv/i2s_audio.c), 5 USART2 Bluetooth (drv/bt_module.c),
 *   6 USB OTG_FS (drv/usb_otg.c).
 * 其他地方使用的中断优先级（数字越小越能抢占）：
 *   1 I2S TX DMA，2 I2S RX DMA（drv/i2s_audio.c），5 USART2 蓝牙（drv/bt_module.c），
 *   6 USB OTG_FS（drv/usb_otg.c）。
 *
 * HINT: if nothing at all is printed on the debug UART, the clock tree is the
 * first suspect: a missing/slow HSE crystal makes clock_init() hang or every
 * baud rate wrong. Halt in the debugger and check where it is stuck.
 * 提示：如果调试 UART 上什么都没打印，首先怀疑时钟树：HSE 晶振缺失或起振慢会使
 * clock_init() 卡住，或使所有波特率出错。在调试器中暂停，查看卡在哪里。
 */
#include "board.h"
#include "clock.h"
#include "systime.h"
#include "gpio.h"
#include "debug.h"

void board_init(void)
{
    clock_init();
    systime_init();
    NVIC_SetPriorityGrouping(3);            /* 4 bits pre-emption, no sub-priority / 4 位抢占优先级，无子优先级 */
    /* SD card-detect switch (low = card present): pull-up set here, long before
     * the first sd_present() call, so the pin never reads floating.
     * SD 卡检测开关（低电平 = 有卡）：上拉在这里设置，远早于第一次 sd_present() 调用，
     * 因此该引脚永远不会读到浮空值。 */
    gpio_in(PIN_SD_DETECT, GPIO_PULLUP);

#if BOARD_DISCOVERY
    /* STM32F407G-DISC1: keep the on-board DAC (CS43L22) in reset, it shares
     * I2S3 pins with the Bluetooth module; deselect the accelerometer on SPI1.
     * STM32F407G-DISC1：让板载 DAC（CS43L22）保持复位，它与蓝牙模块共用 I2S3 引脚；
     * 取消选中 SPI1 上的加速度计。 */
    /* HINT: if Bluetooth audio is garbled on DISC1, check PD4 really is low:
     * an awake CS43L22 drives the shared I2S3 lines too.
     * 提示：如果 DISC1 上蓝牙音频失真，检查 PD4 是否确实为低电平：
     * 处于工作状态的 CS43L22 也会驱动共用的 I2S3 线。 */
    gpio_out(PIN_CS43L22_RESET, GPIO_PP);
    gpio_write(PIN_CS43L22_RESET, 0);
    gpio_out(PIN_LIS3DSH_CS, GPIO_PP);
    gpio_write(PIN_LIS3DSH_CS, 1);           /* CS high = LIS3DSH ignores SPI1 (SD card bus) / CS 高 = LIS3DSH 忽略 SPI1（SD 卡总线） */
    /* USB device mode on CN5: the board's own VBUS power switch must stay
     * off, or it would drive 5 V into the computer's port and make VBUS
     * (PA9) read "cable present" all the time. Sources (docs/datasheets/):
     * MB997 E01 schematic sheet 6: PC0 = OTG_FS_PowerSwitchOn -> U6 EN;
     * STMPS2141 datasheet table 1: the STMPS2141 enable is active low.
     * CN5 上的 USB 设备模式：板子自己的 VBUS 电源开关必须保持关闭，否则它会向电脑端口
     * 输出 5 V，并使 VBUS（PA9）一直读成"有线缆"。来源（docs/datasheets/）：
     * MB997 E01 原理图第 6 页：PC0 = OTG_FS_PowerSwitchOn -> U6 EN；
     * STMPS2141 数据手册 table 1：STMPS2141 的使能为低电平有效。 */
    gpio_out(PIN_OTG_VBUS_SW, GPIO_PP);
    gpio_write(PIN_OTG_VBUS_SW, 1);
#endif
    debug_init();
}
