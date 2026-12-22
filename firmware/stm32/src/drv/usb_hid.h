/*
 * usb_hid.h -- USB keyboard and mouse support (HID class, host side).
 * usb_hid.h —— USB 键盘和鼠标支持（HID 类，主机侧）。
 *
 * The USB-C port (PCB) or the micro-USB port CN5 (Discovery) can work the
 * other way round: Audio Buddy is the USB *host* and a normal USB keyboard
 * or mouse (or the little 2.4 GHz receiver of a wireless set) is the device.
 * Key presses and mouse clicks then control the player like the buttons do
 * (app.c, "USB keyboard and mouse").
 * USB-C 接口（PCB）或 micro-USB 接口 CN5（Discovery）可以反过来工作：
 * Audio Buddy 作为 USB *主机*，普通 USB 键盘或鼠标（或无线套装的 2.4 GHz
 * 小接收器）作为设备。这样按键和鼠标点击就能像按钮一样控制播放器
 * （app.c，"USB keyboard and mouse"）。
 *
 * This file is the portable part, plain C with no registers:
 *   1. enumeration: ask the device what it is (descriptors), give it an
 *      address, pick its keyboard / mouse interfaces, switch it on
 *      (USB 2.0 chapter 9, HID 1.11 chapter 7)
 *   2. reports: read the interrupt IN endpoint every few ms and turn the
 *      bytes into key / button / wheel events (HID 1.11 appendix B, and a
 *      small report-descriptor parser for mice, HID 1.11 6.2.2)
 * The register work (OTG_FS host channels, port reset, low speed) is in
 * drv/usb_host.c; the PC tests (tests/host/test_hid.c) replace it with fake
 * keyboards and mice.
 * 本文件是可移植部分，纯 C 代码，不涉及寄存器：
 *   1. 枚举（enumeration）：询问设备是什么（描述符），给它分配地址，选出它的
 *      键盘/鼠标接口，并启用它（USB 2.0 第 9 章，HID 1.11 第 7 章）
 *   2. 报告（reports）：每隔几毫秒读取一次中断 IN 端点，把字节转换为按键/
 *      按钮/滚轮事件（HID 1.11 附录 B，以及一个用于鼠标的小型报告描述符
 *      解析器，HID 1.11 6.2.2）
 * 寄存器层面的工作（OTG_FS 主机通道、端口复位、低速）在 drv/usb_host.c 中；
 * PC 测试（tests/host/test_hid.c）用模拟的键盘和鼠标替代它。
 *
 * Supported: boot-protocol keyboards (every PC keyboard: BIOS setups need
 * it), mice with or without a wheel, wireless receivers with a keyboard and
 * a mouse interface, low speed (1.5 Mbit/s, most keyboards and mice) and
 * full speed (12 Mbit/s). Not supported: USB hubs (also the hub inside some
 * keyboards), Bluetooth keyboards (the BT module can only be a keyboard
 * itself, docs/usb_keyboard.md section 1), keyboard LEDs (Caps Lock stays
 * dark), consumer-control keys (volume / media keys).
 * 支持：引导协议（boot protocol）键盘（所有 PC 键盘都支持：BIOS 设置需要它）、
 * 带或不带滚轮的鼠标、同时带键盘和鼠标接口的无线接收器、低速（1.5 Mbit/s，
 * 大多数键盘和鼠标）和全速（12 Mbit/s）。不支持：USB 集线器（包括某些键盘
 * 内置的集线器）、蓝牙键盘（蓝牙模块自身只能充当键盘，见 docs/usb_keyboard.md
 * 第 1 节）、键盘指示灯（Caps Lock 灯不亮）、消费类控制键（音量/媒体键）。
 *
 * Sources (docs/datasheets/, page = PDF page):
 *   USB_2.0_specification.pdf (inside the usb.org zip of the offline kit;
 *     chapter 9: standard requests table 9-3, descriptor layouts 9.6)
 *   USB_HID_1.11_specification.pdf: HID descriptor 6.2.1 (p. 32), report
 *     descriptor items 6.2.2 (pp. 33-55), class requests 7.2 (pp. 61-64,
 *     codes on p. 61), boot keyboard / mouse reports appendix B (pp. 69-71)
 *   USB_HID_Usage_Tables_1.5.pdf: Generic Desktop page (X 0x30, Y 0x31,
 *     Wheel 0x38, p. 33), keyboard usage IDs chapter 10 (pp. 89-92)
 * Explained with pictures: docs/usb_keyboard.md.
 * 资料来源（docs/datasheets/，页码 = PDF 页码）：
 *   USB_2.0_specification.pdf（在离线资料包中 usb.org 的 zip 内；
 *     第 9 章：标准请求见表 9-3，描述符布局见 9.6）
 *   USB_HID_1.11_specification.pdf：HID 描述符 6.2.1（p. 32），报告描述符
 *     条目 6.2.2（pp. 33-55），类请求 7.2（pp. 61-64，代码见 p. 61），
 *     引导键盘/鼠标报告见附录 B（pp. 69-71）
 *   USB_HID_Usage_Tables_1.5.pdf：Generic Desktop 页（X 0x30，Y 0x31，
 *     Wheel 0x38，p. 33），键盘用法 ID 见第 10 章（pp. 89-92）
 * 图文说明见 docs/usb_keyboard.md。
 */
#ifndef USB_HID_H
#define USB_HID_H

#include <stdint.h>

/* ---- transfer results (usb_host.c and the test fake) ---- */
/* ---- 传输结果（usb_host.c 和测试用的模拟实现） ---- */
enum {
    UH_BUSY  = 0,               /* still running: poll again                  / 仍在进行：再次轮询 */
    UH_OK    = 1,               /* done; *got = bytes received                / 完成；*got = 收到的字节数 */
    UH_NAK   = 2,               /* interrupt IN: the device had nothing new   / 中断 IN：设备没有新数据 */
    UH_STALL = -1,              /* the device refused the request (STALL)     / 设备拒绝了请求（STALL） */
    UH_ERR   = -2,              /* no answer / CRC / timeout / unplugged      / 无应答 / CRC 错误 / 超时 / 已拔出 */
};

/* ---- transfer layer: drv/usb_host.c on the target, a fake in the host tests ----
 * Non-blocking: *_start() queues the transfer, *_poll() is called every
 * main-loop pass until it returns something other than UH_BUSY.
 * ---- 传输层：目标板上为 drv/usb_host.c，主机测试中为模拟实现 ----
 * 非阻塞：*_start() 将传输排入队列，每次主循环都调用 *_poll()，直到它返回
 * UH_BUSY 以外的值。 */
/* Control transfer to device address dev (0 before SET_ADDRESS) whose
 * endpoint 0 takes mps0-byte packets. setup = the 8-byte SETUP packet; its
 * wLength (bytes 6-7) is the data stage length; data receives an IN data
 * stage (the only kind used here) and must hold wLength bytes.
 * 向设备地址 dev（SET_ADDRESS 之前为 0）发起控制传输，该设备端点 0 的包长为
 * mps0 字节。setup = 8 字节的 SETUP 包；其 wLength（第 6-7 字节）为数据阶段
 * 长度；data 接收 IN 数据阶段（这里只用到这一种），必须能容纳 wLength 字节。 */
void usbh_ctrl_start(uint8_t dev, uint8_t mps0, const uint8_t setup[8], uint8_t *data);
int  usbh_ctrl_poll(uint16_t *got);
/* Interrupt IN pipe 0 or 1: endpoint ep (1..15) of device dev, packets of
 * up to mps bytes. open() resets the data toggle to DATA0. start() asks for
 * one packet (buf must hold mps bytes); poll() says UH_OK (new report),
 * UH_NAK (nothing new), UH_STALL or UH_ERR.
 * 中断 IN 管道 0 或 1：设备 dev 的端点 ep（1..15），包长最多 mps 字节。
 * open() 将数据翻转位（data toggle）复位为 DATA0。start() 请求一个包
 * （buf 必须能容纳 mps 字节）；poll() 返回 UH_OK（新报告）、UH_NAK
 * （无新数据）、UH_STALL 或 UH_ERR。 */
void usbh_intr_open(uint8_t pipe, uint8_t dev, uint8_t ep, uint8_t mps);
void usbh_intr_start(uint8_t pipe, uint8_t *buf);
int  usbh_intr_poll(uint8_t pipe, uint16_t *got);
void usbh_xfer_abort(void);     /* stop every transfer (unplug, give up) / 停止所有传输（拔出、放弃） */

/* ---- events for the app ---- */
/* ---- 提供给应用的事件 ---- */
enum {
    HID_EV_KEY_DOWN = 1,        /* code = HID key usage (0x04 'a' .. 0x65), mods = modifier byte / code = HID 按键用法码（0x04 'a' .. 0x65），mods = 修饰键字节 */
    HID_EV_KEY_REPEAT,          /* the last pressed key is still held (after 500 ms, every 80 ms) / 最后按下的键仍被按住（500 ms 后，每 80 ms 一次） */
    HID_EV_KEY_UP,
    HID_EV_BTN_DOWN,            /* code = mouse button 1 left, 2 right, 3 middle, 4 back, 5 forward / code = 鼠标按键 1 左、2 右、3 中、4 后退、5 前进 */
    HID_EV_BTN_UP,
    HID_EV_WHEEL,               /* value = detents, + = away from you (up), - = towards you / value = 滚轮格数，+ = 向外（向上），- = 向内 */
};
/* modifier byte (boot keyboard report byte 0, HID 1.11 appendix B.1) */
/* 修饰键字节（引导键盘报告第 0 字节，HID 1.11 附录 B.1） */
#define HID_MOD_LCTRL   0x01u
#define HID_MOD_LSHIFT  0x02u
#define HID_MOD_LALT    0x04u
#define HID_MOD_LGUI    0x08u
#define HID_MOD_RCTRL   0x10u
#define HID_MOD_RSHIFT  0x20u
#define HID_MOD_RALT    0x40u
#define HID_MOD_RGUI    0x80u
#define HID_MOD_SHIFT   (HID_MOD_LSHIFT | HID_MOD_RSHIFT)
#define HID_MOD_CTRL    (HID_MOD_LCTRL | HID_MOD_RCTRL)

/* keyboard usage IDs used by the app (HID Usage Tables 1.5 chapter 10,
 * pp. 90-92; letters run 0x04 'a' .. 0x1D 'z', digits 0x1E '1' .. 0x27 '0')
 * 应用用到的键盘用法 ID（HID Usage Tables 1.5 第 10 章，pp. 90-92；字母从
 * 0x04 'a' 到 0x1D 'z'，数字从 0x1E '1' 到 0x27 '0'） */
#define HID_KEY_A           0x04u
#define HID_KEY_LETTER(c)   ((uint8_t)(HID_KEY_A + ((c) - 'a')))
#define HID_KEY_1           0x1Eu
#define HID_KEY_0           0x27u
#define HID_KEY_ENTER       0x28u
#define HID_KEY_ESC         0x29u
#define HID_KEY_BACKSPACE   0x2Au
#define HID_KEY_TAB         0x2Bu
#define HID_KEY_SPACE       0x2Cu
#define HID_KEY_MINUS       0x2Du   /* - and _ / - 和 _ */
#define HID_KEY_EQUAL       0x2Eu   /* = and + / = 和 + */
#define HID_KEY_LBRACKET    0x2Fu   /* [ and { / [ 和 { */
#define HID_KEY_RBRACKET    0x30u   /* ] and } / ] 和 } */
#define HID_KEY_HOME        0x4Au
#define HID_KEY_PAGEUP      0x4Bu
#define HID_KEY_END         0x4Du
#define HID_KEY_PAGEDOWN    0x4Eu
#define HID_KEY_RIGHT       0x4Fu
#define HID_KEY_LEFT        0x50u
#define HID_KEY_DOWN        0x51u
#define HID_KEY_UP          0x52u
#define HID_KEY_KP_MINUS    0x56u
#define HID_KEY_KP_PLUS     0x57u
#define HID_KEY_KP_ENTER    0x58u

typedef struct {
    uint8_t type;               /* HID_EV_xxx */
    uint8_t code;               /* key usage or mouse button number / 按键用法码或鼠标按键编号 */
    uint8_t mods;               /* modifier byte at the time of the event (keys) / 事件发生时的修饰键字节（按键） */
    int8_t  value;              /* wheel detents / 滚轮格数 */
} hid_event_t;

typedef enum {
    HID_ST_NONE = 0,            /* nothing plugged in / 未插入任何设备 */
    HID_ST_ENUM,                /* asking the device what it is / 正在询问设备是什么 */
    HID_ST_READY,               /* keyboard and/or mouse working / 键盘和/或鼠标工作中 */
    HID_ST_FAILED,              /* not usable: hid_error() says why / 不可用：原因见 hid_error() */
} hid_state_t;

/* ---- called by drv/usb_port.c ---- */
/* ---- 由 drv/usb_port.c 调用 ---- */
void hid_attach(uint32_t now_ms);   /* port reset done: a device waits at address 0 / 端口复位完成：有设备在地址 0 等待 */
void hid_detach(void);              /* unplugged / 5 V off: forget it / 已拔出 / 5 V 断电：忘掉该设备 */
void hid_poll(uint32_t now_ms);     /* every main-loop pass / 每次主循环调用 */

/* ---- called by the app ---- */
/* ---- 由应用调用 ---- */
int         hid_get_event(hid_event_t *ev);     /* 1 = *ev filled, 0 = queue empty / 1 = 已填写 *ev，0 = 队列为空 */
hid_state_t hid_state(void);
int         hid_has_keyboard(void);
int         hid_has_mouse(void);
uint16_t    hid_vid(void);                      /* USB vendor / product ID of the device / 设备的 USB 厂商 / 产品 ID */
uint16_t    hid_pid(void);
const char *hid_error(void);                    /* why HID_ST_FAILED ("" otherwise) / 处于 HID_ST_FAILED 的原因（否则为 ""） */
uint32_t    hid_reports(void);                  /* reports received (activity counter) / 已收到的报告数（活动计数器） */

/* ---- parsers, public for the PC tests ---- */
/* ---- 解析器，为 PC 测试而公开 ---- */
/* One HID interface found in a configuration descriptor. */
/* 在配置描述符中找到的一个 HID 接口。 */
typedef struct {
    uint8_t  iface;             /* bInterfaceNumber */
    uint8_t  subclass;          /* 1 = boot interface / 1 = 引导接口 */
    uint8_t  protocol;          /* boot protocol: 1 keyboard, 2 mouse, 0 none / 引导协议：1 键盘，2 鼠标，0 无 */
    uint8_t  ep;                /* interrupt IN endpoint number (1..15) / 中断 IN 端点号（1..15） */
    uint8_t  mps;               /* its wMaxPacketSize (<= 64) / 其 wMaxPacketSize（<= 64） */
    uint8_t  interval;          /* its bInterval, ms / 其 bInterval，单位 ms */
    uint16_t rdesc_len;         /* report descriptor length (HID descriptor) / 报告描述符长度（来自 HID 描述符） */
} hid_iface_t;
/* Walk a configuration descriptor (with its interface, HID and endpoint
 * descriptors). Fills up to max HID interfaces that have an interrupt IN
 * endpoint; returns how many. *cfg_value = bConfigurationValue.
 * 遍历配置描述符（及其接口、HID 和端点描述符）。最多填写 max 个带中断 IN
 * 端点的 HID 接口；返回填写的个数。*cfg_value = bConfigurationValue。 */
int hid_parse_config(const uint8_t *d, uint16_t len, hid_iface_t *out, int max, uint8_t *cfg_value);

/* Where a mouse puts its buttons, X, Y and wheel inside its report. */
/* 鼠标在其报告中放置按键、X、Y 和滚轮的位置。 */
typedef struct {
    uint8_t  ok;                /* 1 = an X axis (relative) was found / 1 = 找到了（相对）X 轴 */
    uint8_t  report_id;         /* 0 = the device sends no report ID byte / 0 = 设备不发送报告 ID 字节 */
    uint16_t btn_bit[5];        /* bit offset of buttons 1..5, 0xFFFF = none / 按键 1..5 的位偏移，0xFFFF = 无 */
    uint16_t x_bit, y_bit, w_bit;
    uint8_t  x_size, y_size, w_size;    /* bits; w_size 0 = no wheel / 位数；w_size 为 0 = 无滚轮 */
} hid_mouse_map_t;
/* Read a report descriptor (HID 1.11 6.2.2) and find the mouse fields.
 * Returns 1 if the result is usable (m->ok).
 * 读取报告描述符（HID 1.11 6.2.2）并找出鼠标字段。结果可用（m->ok）时返回 1。 */
int hid_parse_mouse(const uint8_t *d, uint16_t len, hid_mouse_map_t *m);
/* The fixed boot-protocol mouse layout (HID 1.11 appendix B.2). */
/* 固定的引导协议鼠标布局（HID 1.11 附录 B.2）。 */
void hid_boot_mouse_map(hid_mouse_map_t *m);

#endif
