/*
 * testpoint.h -- two oscilloscope test points (TP1, TP2) for timing checks.
 *
 * A test point is a spare pin the firmware drives HIGH while one piece of
 * code runs. On a scope the pulse width is how long that code took, the
 * distance between pulses is how often it runs, and two channels show
 * whether one interrupt delays the other.
 *   TP1 = audio refill of the codec port (drv/i2s_audio.c, half_done()):
 *         one pulse per half buffer (240 frames: 5.44 ms at 44.1 kHz).
 *   TP2 = USB interrupt (drv/usb_otg.c, OTG_FS_IRQHandler), device and host.
 * Pins (board.h): PCB TP1 = PB3 on J1 pin 6 (SWD header, SWO), TP2 = PE13
 * (IC pin 44, no pad); Discovery TP1 = PE13, TP2 = PE14 (header P1).
 * Off by default: build with AB_TESTPOINTS=1 (Keil: Options for Target ->
 * C/C++ -> Define). When off, every macro below is empty: no code, no pins.
 * Full guide with scope settings: docs/testpoints.md.
 *
 * testpoint.h —— 两个示波器测试点（TP1、TP2），用于时序检查。
 *
 * 测试点是一个空闲引脚：某段代码运行期间固件把它驱动为高电平。在示波器上，
 * 脉冲宽度就是这段代码的耗时，脉冲间距就是它运行的频率，两个通道还能显示一个
 * 中断是否延误了另一个。
 *   TP1 = 编解码器端口的音频补充（drv/i2s_audio.c，half_done()）：每半个缓冲区
 *         一个脉冲（240 帧：44.1 kHz 时为 5.44 ms）。
 *   TP2 = USB 中断（drv/usb_otg.c，OTG_FS_IRQHandler），设备和主机模式都有。
 * 引脚（board.h）：PCB 上 TP1 = PB3，位于 J1 第 6 脚（SWD 插座，SWO），
 * TP2 = PE13（芯片第 44 脚，没有焊盘）；Discovery 上 TP1 = PE13，TP2 = PE14
 * （插针 P1）。默认关闭：用 AB_TESTPOINTS=1 编译（Keil：Options for Target ->
 * C/C++ -> Define）。关闭时下面的每个宏都是空的：不产生代码，不占用引脚。
 * 含示波器设置的完整说明：docs/testpoints.zh-CN.md。
 */
#ifndef TESTPOINT_H
#define TESTPOINT_H

#include "board.h"

#if AB_TESTPOINTS
void testpoint_init(void);      /* pins as outputs, low (board_init) / 把引脚设为输出、低电平（board_init 中调用） */
void testpoint_report(void);    /* boot log line: which pin is which / 启动日志中的一行：哪个引脚对应什么 */
/* HAL_GPIO_WritePin writes BSRR: one store, safe from any interrupt level.
 * The macros take no argument on purpose: AB_GPIO_PORT(PIN_TPx) must see the
 * pin name, not its expansion (see AB_GPIO_PORT in board.h).
 * HAL_GPIO_WritePin 写的是 BSRR：一次存储操作，在任何中断级别中使用都安全。
 * 这些宏故意不带参数：AB_GPIO_PORT(PIN_TPx) 必须看到引脚名，而不是它展开后的
 * 内容（见 board.h 中的 AB_GPIO_PORT）。 */
#define TP1_HIGH()  HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_TP1), AB_GPIO_MASK(PIN_TP1), GPIO_PIN_SET)
#define TP1_LOW()   HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_TP1), AB_GPIO_MASK(PIN_TP1), GPIO_PIN_RESET)
#define TP2_HIGH()  HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_TP2), AB_GPIO_MASK(PIN_TP2), GPIO_PIN_SET)
#define TP2_LOW()   HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_TP2), AB_GPIO_MASK(PIN_TP2), GPIO_PIN_RESET)
#else
#define testpoint_init()    ((void)0)
#define testpoint_report()  ((void)0)
#define TP1_HIGH()  ((void)0)
#define TP1_LOW()   ((void)0)
#define TP2_HIGH()  ((void)0)
#define TP2_LOW()   ((void)0)
#endif

#endif
