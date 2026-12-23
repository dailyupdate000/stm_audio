/*
 * usb_host.h -- STM32F4 (F429 PCB / F407 Discovery) USB OTG_FS peripheral in HOST mode, for a USB
 * keyboard or mouse (drv/usb_hid.c decides what to send).
 * usb_host.h —— STM32F4（F429 PCB / F407 Discovery）的 USB OTG_FS 外设工作在主机模式
 * （HOST mode），用于连接 USB 键盘或鼠标（发送什么由 drv/usb_hid.c 决定）。
 *
 * The same peripheral and pins as the USB drive (drv/usb_otg.c, device
 * mode): PA11 = D-, PA12 = D+. Only one of the two runs at a time;
 * drv/usb_port.c decides which (cable type) and switches the 5 V.
 * 与 U盘功能（drv/usb_otg.c，设备模式）使用相同的外设和引脚：PA11 = D-，
 * PA12 = D+。两者同一时间只能运行一个；由 drv/usb_port.c 决定运行哪个
 * （根据线缆类型）并切换 5 V 供电。
 *
 * Built on the STM32Cube HAL HCD driver (stm32f4xx_hal_hcd.c). The HAL's
 * interrupt handler runs the bus side (OTG_FS_IRQHandler in usb_otg.c ->
 * HAL_HCD_IRQHandler, priority 6, below the audio interrupts); the
 * keyboard / mouse layer starts transfers and polls their results from the
 * main loop: keyboards and mice send a few 8-byte reports per second, a
 * main-loop pass takes ~1-3 ms, so that is fast enough.
 * 基于 STM32Cube HAL 的 HCD 驱动（stm32f4xx_hal_hcd.c）。总线一侧由 HAL 的中断
 * 处理函数完成（usb_otg.c 中的 OTG_FS_IRQHandler -> HAL_HCD_IRQHandler，优先级 6，
 * 低于音频中断）；键盘 / 鼠标层在主循环中启动传输并轮询结果：键盘和鼠标每秒
 * 只发送少量 8 字节报告，一次主循环约 1-3 ms，所以足够快。
 *
 * What it does:
 *   port:      wait for a device (PCSTS), 100 ms debounce, 60 ms bus
 *              reset, read its speed, set the PHY clock for low speed
 *              (6 MHz) or full speed (48 MHz), 20 ms recovery -> ready
 *   transfers: control (SETUP / DATA IN / STATUS) and interrupt IN, the
 *              usbh_*() functions declared in usb_hid.h
 * 功能：
 *   端口：等待设备接入（PCSTS），100 ms 消抖，60 ms 总线复位，读取设备速度，
 *         为低速（6 MHz）或全速（48 MHz）设置 PHY 时钟，20 ms 恢复 -> 就绪
 *   传输：控制传输（SETUP / DATA IN / STATUS）和中断 IN 传输，即 usb_hid.h
 *         中声明的 usbh_*() 函数
 *
 * Channels (OTG_FS has 8, RM0090 34.6.3 p. 1241): 0 = control OUT (SETUP, status
 * OUT), 1 = control IN (data, status IN), 2 / 3 = interrupt IN pipes 0 / 1.
 * 通道（OTG_FS 共有 8 个，RM0090 34.6.3 p. 1241）：0 = 控制 OUT（SETUP、状态 OUT），
 * 1 = 控制 IN（数据、状态 IN），2 / 3 = 中断 IN 管道 0 / 1。
 *
 * Sources: RM0090 rev 23 (RM0090_STM32F407_reference_manual.pdf from
 * st.com or the offline kit, not in the repository; page = PDF page) section 34.17.2 host initialization
 * (p. 1324), 34.17.4 host programming model (pp. 1325-1341), FIFO sizes
 * 34.12 (pp. 1248-1249), registers
 * HCFG / HFIR (p. 1280), HPRT (pp. 1283-1285), HCCHAR (p. 1286), HCINT
 * (p. 1287), HCTSIZ (p. 1289), GRXSTSR host format (p. 1274).
 * USB 2.0 7.1.7.3 / 7.1.7.5 timings (attach debounce 100 ms p. 178,
 * root-port reset >= 50 ms p. 181, reset recovery 10 ms p. 179).
 * Explained with pictures: docs/usb_keyboard.md sections 4-5.
 * 资料来源：RM0090 rev 23（RM0090_STM32F407_reference_manual.pdf，从 st.com 或离线工具包获取，不在仓库中；
 * 页码 = PDF 页码）34.17.2 节主机初始化（p. 1324），34.17.4 主机编程模型
 * （pp. 1325-1341），FIFO 大小 34.12（pp. 1248-1249），寄存器
 * HCFG / HFIR（p. 1280）、HPRT（pp. 1283-1285）、HCCHAR（p. 1286）、HCINT
 * （p. 1287）、HCTSIZ（p. 1289）、GRXSTSR 主机格式（p. 1274）。
 * USB 2.0 7.1.7.3 / 7.1.7.5 时序（接入消抖 100 ms p. 178，根端口复位 >= 50 ms
 * p. 181，复位恢复 10 ms p. 179）。
 * 图解说明见 docs/usb_keyboard.md 第 4-5 节。
 */
#ifndef USB_HOST_H
#define USB_HOST_H

#include <stdint.h>

/* usbh_port_poll() results
 * usbh_port_poll() 的返回值 */
enum { USBH_EV_NONE = 0, USBH_EV_ATTACHED = 1, USBH_EV_DETACHED = -1 };

void usbh_start(void);          /* peripheral on as host (the 5 V is switched by usb_port.c) / 以主机方式打开外设（5 V 由 usb_port.c 切换） */
void usbh_stop(void);           /* peripheral off, pins released / 关闭外设，释放引脚 */
int  usbh_running(void);
int  usbh_port_poll(uint32_t now_ms);   /* every main-loop pass: USBH_EV_xxx once per change / 每次主循环调用：每次变化返回一次 USBH_EV_xxx */
int  usbh_device_ready(void);   /* a device is attached, reset and addressable / 设备已接入、已复位且可寻址 */
int  usbh_low_speed(void);      /* 1 = 1.5 Mbit/s device, 0 = 12 Mbit/s / 1 = 1.5 Mbit/s 设备，0 = 12 Mbit/s */
uint32_t usbh_errors(void);     /* transfer errors since start (console) / 启动以来的传输错误数（控制台） */

#endif
