/*
 * usb_otg.h -- STM32F4 (F429 PCB / F407 Discovery) USB OTG_FS peripheral in device mode, as a USB
 * drive (mass storage, drv/usb_msc.c) for copying audio from a computer.
 * usb_otg.h —— STM32F4（F429 PCB / F407 Discovery）的 USB OTG_FS 外设，工作在设备模式，
 * 作为 U盘（大容量存储，drv/usb_msc.c）用于从电脑拷贝音频。
 *
 * Pins: PA11 = D-, PA12 = D+ (AF10), 48 MHz USB clock from PLLQ (clock.c).
 * VBUS (5 V from the cable) is read on a plain GPIO through a divider
 * (PCB: PA8, Discovery: PA9) instead of the peripheral's own VBUS sensing,
 * so PA9 stays free for the debug UART on the PCB.
 * 引脚：PA11 = D-，PA12 = D+（AF10），48 MHz USB 时钟来自 PLLQ（clock.c）。
 * VBUS（来自线缆的 5 V）经分压器由一个普通 GPIO 读取（PCB：PA8，Discovery：PA9），
 * 而不是用外设自带的 VBUS 检测，这样在 PCB 上 PA9 可留给调试 UART。
 *
 * Life cycle (all from the main loop, usb_poll()):
 *   cable in (VBUS high 50 ms) and usb_enable(1)
 *       -> peripheral on, D+ pull-up on: the computer enumerates us
 *          (all of that runs in OTG_FS_IRQHandler, even while audio plays)
 *       -> SET_CONFIGURATION: usb_configured() = 1; the app then hands the
 *          card over (msc_set_medium(1)) and shows the USB screen
 *   cable out, or usb_enable(0)
 *       -> D+ pull-up off (the computer sees the drive vanish), peripheral off
 * 生命周期（全部在主循环的 usb_poll() 中）：插入线缆（VBUS 高电平 50 ms）且 usb_enable(1)
 * -> 打开外设，打开 D+ 上拉：电脑对我们进行枚举（这些全在 OTG_FS_IRQHandler 中运行，
 * 即使正在播放音频）-> SET_CONFIGURATION：usb_configured() = 1；随后应用把卡交出去
 * （msc_set_medium(1)）并显示 USB 界面。拔出线缆或 usb_enable(0) -> 关闭 D+ 上拉
 * （电脑看到驱动器消失），关闭外设。
 *
 * A wall charger also gives VBUS but never configures the device, so
 * charging alone does not interrupt playback.
 * 墙式充电器同样提供 VBUS，但从不配置设备，所以仅充电不会中断播放。
 */
#ifndef USB_OTG_H
#define USB_OTG_H

#include <stdint.h>

void usb_init(void);            /* pins only; the peripheral starts when VBUS appears / 只配置引脚；VBUS 出现时外设才启动 */
void usb_poll(void);            /* main loop: VBUS, connect / disconnect, mass storage / 主循环：VBUS、连接 / 断开、大容量存储 */
void usb_enable(int on);        /* 0 = stay disconnected (charge only) even with a cable / 0 = 即使插着线也保持断开（仅充电） */
void usb_shutdown(void);        /* power-off path: peripheral off at once / 关机路径：立即关闭外设 */

int  usb_vbus(void);            /* cable with 5 V present (debounced) / 有 5 V 的线缆插入（已消抖） */
int  usb_connected(void);       /* peripheral running, pull-up on / 外设运行中，上拉已打开 */
int  usb_configured(void);      /* a computer has set us up: the USB drive is in use / 电脑已完成配置：U盘正在使用 */
int  usb_suspended(void);       /* computer asleep / port suspended / 电脑休眠 / 端口挂起 */

#endif
