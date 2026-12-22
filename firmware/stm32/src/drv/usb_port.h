/*
 * usb_port.h -- who owns the USB port: a computer (USB drive) or a
 * keyboard / mouse (we are the host and give it 5 V).
 * usb_port.h —— USB 口归谁使用：电脑（U盘模式），还是键盘 / 鼠标（我们作为
 * 主机并向其提供 5 V）。
 *
 *   cable                          what we see                   role
 *   ---------------------------    --------------------------    ----------------
 *   USB-C to computer / charger    TUSB320 "attached as sink"    DEVICE (usb_otg.c)
 *   USB-C OTG adapter + keyboard   TUSB320 ID pin low            HOST   (usb_host.c)
 *   Discovery: micro-B cable       CN5 ID (PA10) floating, high  DEVICE
 *   Discovery: OTG adapter         CN5 ID (PA10) grounded, low   HOST
 *
 * 上表：线缆（cable）、我们检测到的状态（what we see）、角色（role）。
 * USB-C 接电脑 / 充电器时 TUSB320 报告 "attached as sink"，角色为 DEVICE；
 * USB-C OTG 转接头 + 键盘时 TUSB320 ID 引脚为低，角色为 HOST；Discovery 板上
 * micro-B 线缆时 CN5 ID（PA10）悬空为高，角色为 DEVICE；接 OTG 转接头时 CN5 ID
 * （PA10）接地为低，角色为 HOST。
 *
 * In the HOST role this file switches the 5 V on (PCB: charger off, boost
 * on, power switch on; Discovery: the board's own STMPS2141 via PC0),
 * watches the switch's over-current flag and feeds usb_hid.c. In the
 * DEVICE role it simply runs the USB drive like before.
 * 在 HOST 角色下，本文件打开 5 V 输出（PCB：关闭充电器、打开升压、打开电源
 * 开关；Discovery：通过 PC0 控制板载的 STMPS2141），监视电源开关的过流标志，
 * 并向 usb_hid.c 提供数据。在 DEVICE 角色下，它像以前一样运行U盘功能。
 *
 * Safety rules (docs/usb_keyboard.md section 3):
 *   - never switch our 5 V on while VBUS is already there (someone else
 *     powers the cable: a computer, a charger, a powered OTG Y-cable)
 *   - charger off BEFORE the boost goes on, back on after it is off
 *   - over-current (STMPS2141 limit 0.6-1.0 A, short circuit): 5 V off
 *     at once, stays off until the adapter is unplugged
 *   - every pin's reset state (MCU off, firmware crashed) = the old
 *     behaviour: sink only, charging, no 5 V out
 * 安全规则（docs/usb_keyboard.md 第 3 节）：
 *   - VBUS 已存在时（有别的设备在给线缆供电：电脑、充电器、带供电的 OTG Y 型
 *     线），绝不打开我们的 5 V
 *   - 升压打开之前先关闭充电器，升压关闭之后再重新打开充电器
 *   - 过流（STMPS2141 限流 0.6-1.0 A，短路）：立即关闭 5 V，并保持关闭直到
 *     拔下转接头
 *   - 每个引脚的复位状态（MCU 断电、固件崩溃）= 原有行为：仅作受电端（sink），
 *     正常充电，不对外输出 5 V
 */
#ifndef USB_PORT_H
#define USB_PORT_H

#include <stdint.h>

typedef enum {
    USBP_DEVICE = 0,        /* USB drive side (or nothing plugged) / U盘一侧（或什么都没插） */
    USBP_HOST,              /* keyboard / mouse side, 5 V on / 键盘 / 鼠标一侧，5 V 打开 */
    USBP_FAULT,             /* over-current: 5 V off until unplugged / 过流：5 V 关闭直到拔出 */
} usbp_role_t;

void        usb_port_init(void);
/* Main loop, every pass. drive_ok = USB drive allowed (setting, not held
 * after an eject); keys_ok = USB keyboard / mouse allowed (setting).
 * 主循环每轮调用。drive_ok = 允许U盘功能（由设置决定，且未处于弹出后的保持
 * 状态）；keys_ok = 允许 USB 键盘 / 鼠标（由设置决定）。 */
void        usb_port_poll(uint32_t now_ms, int drive_ok, int keys_ok);
void        usb_port_shutdown(void);        /* power off: everything off now / 关机：立即全部关闭 */

usbp_role_t usb_port_role(void);
int         usb_port_ext_vbus(void);        /* host role but 5 V came from elsewhere / 主机角色，但 5 V 来自外部 */
const char *usb_port_tc_state(void);        /* PCB: TUSB320 state for the console ("" on Discovery) / PCB：供控制台显示的 TUSB320 状态（Discovery 上为 ""） */

#endif
