/* board.c -- clocks, time base, debug UART, and parking of on-board parts.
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
 * Interrupt priorities used elsewhere (lower number pre-empts higher):
 *   1 I2S TX DMA, 2 I2S RX DMA (drv/i2s_audio.c), 5 USART2 Bluetooth (drv/bt_module.c),
 *   6 USB OTG_FS (drv/usb_otg.c).
 *
 * HINT: if nothing at all is printed on the debug UART, the clock tree is the
 * first suspect: a missing/slow HSE crystal makes clock_init() hang or every
 * baud rate wrong. Halt in the debugger and check where it is stuck.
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
    NVIC_SetPriorityGrouping(3);            /* 4 bits pre-emption, no sub-priority */
    /* SD card-detect switch (low = card present): pull-up set here, long before
     * the first sd_present() call, so the pin never reads floating. */
    gpio_in(PIN_SD_DETECT, GPIO_PULLUP);

#if BOARD_DISCOVERY
    /* STM32F407G-DISC1: keep the on-board DAC (CS43L22) in reset, it shares
     * I2S3 pins with the Bluetooth module; deselect the accelerometer on SPI1. */
    /* HINT: if Bluetooth audio is garbled on DISC1, check PD4 really is low:
     * an awake CS43L22 drives the shared I2S3 lines too. */
    gpio_out(PIN_CS43L22_RESET, GPIO_PP);
    gpio_write(PIN_CS43L22_RESET, 0);
    gpio_out(PIN_LIS3DSH_CS, GPIO_PP);
    gpio_write(PIN_LIS3DSH_CS, 1);           /* CS high = LIS3DSH ignores SPI1 (SD card bus) */
    /* USB device mode on CN5: the board's own VBUS power switch must stay
     * off, or it would drive 5 V into the computer's port and make VBUS
     * (PA9) read "cable present" all the time. Sources (docs/datasheets/):
     * MB997 E01 schematic sheet 6: PC0 = OTG_FS_PowerSwitchOn -> U6 EN;
     * STMPS2141 datasheet table 1: the STMPS2141 enable is active low. */
    gpio_out(PIN_OTG_VBUS_SW, GPIO_PP);
    gpio_write(PIN_OTG_VBUS_SW, 1);
#endif
    debug_init();
}
