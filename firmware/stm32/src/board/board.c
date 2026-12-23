/* board.c -- clocks, time base, debug UART, and parking of on-board parts.
 * board.c —— 时钟、时基、调试 UART，以及让板载器件进入闲置状态。
 *
 * board_init() is the very first call in main(), before any driver init.
 * Order matters:
 *   1. HAL_Init()     NVIC grouping NVIC_PRIORITYGROUP_4 (4 bits pre-emption,
 *                     no sub-priority: the numeric priorities used by the
 *                     drivers are all pre-emption levels, 0 = most urgent),
 *                     flash prefetch + caches, SysTick 1 ms at the HSI clock
 *                     (stm32f4xx_hal.c, HAL_Init).
 *   2. clock_init()   HSE 8 MHz -> PLL -> SYSCLK 168 MHz, APB1 42 MHz, APB2 84 MHz
 *                     (constants in board.h). Every baud rate / timer / SPI
 *                     divider in the drivers assumes these values.
 *   3. systime_init() SysTick 1 ms tick at priority 6 (millis() = HAL_GetTick())
 *                     + DWT cycle counter (delay_us(), and the I2C driver's
 *                     timeouts use DWT->CYCCNT).
 *   4. GPIO port clocks A..E and H, once for the whole firmware (the drivers
 *                     rely on it and call HAL_GPIO_Init directly); then the
 *                     SD card-detect pull-up (so sd_present() is valid early).
 *   5. DISC1 only:    silence on-board chips that share our pins, and keep
 *                     the micro-USB VBUS switch off (USB device mode).
 *   6. debug_init()   USART1 log output; LOGI/LOGE work only after this.
 *
 * board_init() 是 main() 中的第一个调用，在任何驱动初始化之前。顺序很重要：
 *   1. HAL_Init()：NVIC 分组 NVIC_PRIORITYGROUP_4（4 位抢占优先级，无子优先级：
 *      驱动使用的数字优先级全部为抢占级别，0 = 最紧急）、闪存预取 + 缓存、
 *      以 HSI 时钟启动 1 ms SysTick（stm32f4xx_hal.c，HAL_Init）。
 *   2. clock_init()：HSE 8 MHz -> PLL -> SYSCLK 168 MHz，APB1 42 MHz，APB2 84 MHz
 *      （常量在 board.h 中）。驱动中所有波特率 / 定时器 / SPI 分频都假定是这些值。
 *   3. systime_init()：优先级 6 的 SysTick 1 ms 节拍（millis() = HAL_GetTick()）
 *      + DWT 周期计数器（delay_us() 以及 I2C 驱动的超时都使用 DWT->CYCCNT）。
 *   4. GPIO 端口 A..E 和 H 的时钟，为整个固件统一打开一次（各驱动依赖这一点，
 *      直接调用 HAL_GPIO_Init）；然后设置 SD 卡检测上拉（使 sd_present() 尽早有效）。
 *   5. 仅 DISC1：让与我们共用引脚的板载芯片保持静默，并保持 micro-USB 的 VBUS 开关关闭
 *      （USB 设备模式）。
 *   6. debug_init()：USART1 日志输出；只有在此之后 LOGI/LOGE 才能工作。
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
#include "debug.h"
#include "testpoint.h"

#if BOARD_DISCOVERY
/* Push-pull output, no pull, medium speed (what the old gpio_out() set).
 * The level is written to ODR first, so the pin starts at that level
 * instead of glitching through 0.
 * 推挽输出、无上下拉、中速（与旧的 gpio_out() 相同）。先把电平写入 ODR，
 * 这样引脚一开始就是该电平，而不会先短暂输出 0。 */
static void park_out(GPIO_TypeDef *port, uint16_t mask, GPIO_PinState level)
{
    GPIO_InitTypeDef g = {0};
    HAL_GPIO_WritePin(port, mask, level);
    g.Pin   = mask;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(port, &g);
}
#endif

void board_init(void)
{
    /* Also sets NVIC_PRIORITYGROUP_4 (was NVIC_SetPriorityGrouping(3)) and
     * the flash prefetch / instruction / data caches (stm32f4xx_hal_conf.h).
     * 同时设置 NVIC_PRIORITYGROUP_4（原来是 NVIC_SetPriorityGrouping(3)）以及
     * 闪存预取 / 指令 / 数据缓存（stm32f4xx_hal_conf.h）。 */
    HAL_Init();
    clock_init();
    systime_init();

    /* Every GPIO port either board uses (A..E), plus H (PH0/PH1 = the HSE
     * crystal pins). The drivers do not enable port clocks themselves.
     * 两块板子用到的所有 GPIO 端口（A..E），以及 H（PH0/PH1 = HSE 晶振引脚）。
     * 各驱动自己不再打开端口时钟。 */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    testpoint_init();           /* scope test points, only with AB_TESTPOINTS=1 / 示波器测试点，仅在 AB_TESTPOINTS=1 时 */

    /* SD card-detect switch (low = card present): pull-up set here, long before
     * the first sd_present() call, so the pin never reads floating.
     * SD 卡检测开关（低电平 = 有卡）：上拉在这里设置，远早于第一次 sd_present() 调用，
     * 因此该引脚永远不会读到浮空值。 */
    GPIO_InitTypeDef g = {0};
    g.Pin  = AB_GPIO_MASK(PIN_SD_DETECT);
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_SD_DETECT), &g);

#if BOARD_DISCOVERY
    /* STM32F407G-DISC1: keep the on-board DAC (CS43L22) in reset, it shares
     * I2S3 pins with the Bluetooth module; deselect the accelerometer on SPI1.
     * STM32F407G-DISC1：让板载 DAC（CS43L22）保持复位，它与蓝牙模块共用 I2S3 引脚；
     * 取消选中 SPI1 上的加速度计。 */
    /* HINT: if Bluetooth audio is garbled on DISC1, check PD4 really is low:
     * an awake CS43L22 drives the shared I2S3 lines too.
     * 提示：如果 DISC1 上蓝牙音频失真，检查 PD4 是否确实为低电平：
     * 处于工作状态的 CS43L22 也会驱动共用的 I2S3 线。 */
    park_out(AB_GPIO_PORT(PIN_CS43L22_RESET), AB_GPIO_MASK(PIN_CS43L22_RESET), GPIO_PIN_RESET);
    park_out(AB_GPIO_PORT(PIN_LIS3DSH_CS), AB_GPIO_MASK(PIN_LIS3DSH_CS), GPIO_PIN_SET);   /* CS high = LIS3DSH ignores SPI1 (SD card bus) / CS 高 = LIS3DSH 忽略 SPI1（SD 卡总线） */
    /* USB device mode on CN5: the board's own VBUS power switch must stay
     * off, or it would drive 5 V into the computer's port and make VBUS
     * (PA9) read "cable present" all the time. Sources: MB997 E01 schematic
     * sheet 6 (from st.com, see docs/datasheets/README.md): PC0 =
     * OTG_FS_PowerSwitchOn -> U6 EN; STMPS2141 datasheet table 1
     * (docs/datasheets/): the STMPS2141 enable is active low.
     * CN5 上的 USB 设备模式：板子自己的 VBUS 电源开关必须保持关闭，否则它会向电脑端口
     * 输出 5 V，并使 VBUS（PA9）一直读成"有线缆"。来源：MB997 E01 原理图第 6 页
     * （从 st.com 获取，见 docs/datasheets/README.zh-CN.md）：PC0 =
     * OTG_FS_PowerSwitchOn -> U6 EN；STMPS2141 数据手册 table 1
     * （docs/datasheets/）：STMPS2141 的使能为低电平有效。 */
    park_out(AB_GPIO_PORT(PIN_OTG_VBUS_SW), AB_GPIO_MASK(PIN_OTG_VBUS_SW), GPIO_PIN_SET);
#endif
    debug_init();
    testpoint_report();         /* boot log: "test points on: TP1 ..." (only with AB_TESTPOINTS=1) / 启动日志："test points on: TP1 ..."（仅在 AB_TESTPOINTS=1 时） */
}
