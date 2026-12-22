/*
 * usb_std.h -- USB descriptors and control requests (endpoint 0) for the
 * "USB drive" feature. Hardware independent: it only decides WHAT to answer.
 * drv/usb_otg.c (STM32 registers) calls usb_std_setup() for every SETUP
 * packet and carries out the reply; tests/host/test_main.c calls it directly.
 * usb_std.h —— "U盘"（USB drive）功能的 USB 描述符与控制请求（端点 0）。与硬件
 * 无关：它只决定"回答什么"。drv/usb_otg.c（操作 STM32 寄存器）对每个 SETUP 包调用
 * usb_std_setup() 并执行应答；tests/host/test_main.c 则直接调用它。
 *
 * The device is one USB Mass Storage interface (class 0x08, SCSI transparent
 * command set 0x06, Bulk-Only Transport 0x50) with two bulk endpoints:
 *     EP1 IN  (0x81) 64 bytes   device -> computer
 *     EP1 OUT (0x01) 64 bytes   computer -> device
 * Full speed (12 Mbit/s) only. Every computer OS has a built-in driver for
 * this class, so no driver or app is needed on the laptop.
 * 设备是一个 USB 大容量存储（Mass Storage）接口（class 0x08，SCSI transparent
 * command set 0x06，Bulk-Only Transport 0x50），带两个批量端点：EP1 IN（0x81，
 * 64 字节，设备 -> 电脑）和 EP1 OUT（0x01，64 字节，电脑 -> 设备）。仅支持全速
 * （12 Mbit/s）。所有电脑操作系统都内置该类的驱动，因此笔记本上无需安装驱动或应用。
 *
 * References: USB 2.0 spec chapter 9 (standard requests, descriptors);
 * USB Mass Storage Class Bulk-Only Transport 1.0 section 3 (class requests).
 * 参考资料：USB 2.0 规范第 9 章（标准请求、描述符）；USB Mass Storage Class
 * Bulk-Only Transport 1.0 第 3 节（类请求）。
 */
#ifndef USB_STD_H
#define USB_STD_H

#include <stdint.h>

#define USB_EP0_SIZE        64u
#define USB_BULK_SIZE       64u         /* full-speed bulk maximum / 全速批量传输最大值 */
#define USB_EP_MSC_IN       0x81u
#define USB_EP_MSC_OUT      0x01u

/* Vendor / product ID. 0x1209:0x0001 is the pid.codes *test* ID: fine for
 * your own use (the OS loads its standard mass-storage driver by class, not
 * by ID). If you sell or publish the hardware, request a free PID for open
 * hardware at https://pid.codes and change USB_PID.
 * 厂商 / 产品 ID。0x1209:0x0001 是 pid.codes 的"测试"ID：自用没有问题（操作系统
 * 按类而不是按 ID 加载其标准大容量存储驱动）。如果要销售或公开发布该硬件，请到
 * https://pid.codes 为开源硬件申请一个免费 PID，并修改 USB_PID。 */
#define USB_VID             0x1209u
#define USB_PID             0x0001u

/* What the hardware layer must do with a SETUP packet.
 * 硬件层对一个 SETUP 包必须执行的操作。 */
typedef enum {
    USBC_STALL = 0,     /* unsupported request: STALL the data/status stage   / 不支持的请求：在数据/状态阶段 STALL */
    USBC_DATA_IN,       /* send data[0..len) (already clipped to wLength)      / 发送 data[0..len)（已按 wLength 截断） */
    USBC_STATUS         /* no data stage: send the zero-length status packet   / 无数据阶段：发送零长度状态包 */
} usbc_kind_t;

/* Side effect to apply (on top of the reply).
 * 需要（在应答之外）执行的附加动作。 */
typedef enum {
    USBA_NONE = 0,
    USBA_SET_ADDRESS,   /* arg = new address (STM32 OTG: write it BEFORE the status stage) / arg = 新地址（STM32 OTG：须在状态阶段之前写入） */
    USBA_SET_CONFIG,    /* arg = 0 (unconfigure) or 1 (open the bulk endpoints)           / arg = 0（取消配置）或 1（打开批量端点） */
    USBA_CLEAR_HALT,    /* arg = endpoint address (0x81 / 0x01)                           / arg = 端点地址（0x81 / 0x01） */
    USBA_SET_HALT,      /* arg = endpoint address                                         / arg = 端点地址 */
    USBA_MSC_RESET      /* Bulk-Only Mass Storage Reset: restart the transport            / Bulk-Only Mass Storage Reset：重启传输层 */
} usba_action_t;

typedef struct {
    usbc_kind_t   kind;
    const uint8_t *data;
    uint16_t      len;
    usba_action_t action;
    uint8_t       arg;
} usb_ctrl_t;

/* Endpoint halt state the layer reports in GET_STATUS; the hardware layer
 * keeps it up to date (usb_otg.c sets it when it stalls an endpoint).
 * 本层在 GET_STATUS 中报告的端点停止（halt）状态；由硬件层负责更新
 * （usb_otg.c 在 STALL 某个端点时设置它）。 */
typedef struct {
    uint8_t config;         /* 0 = not configured, 1 = configured          / 0 = 未配置，1 = 已配置 */
    uint8_t halt_in;        /* EP1 IN stalled                              / EP1 IN 已 STALL */
    uint8_t halt_out;       /* EP1 OUT stalled                             / EP1 OUT 已 STALL */
} usb_std_state_t;

/* serial: 1..24 characters (A-Z, 0-9); the Bulk-Only spec asks for at least
 * 12 hex digits. usb_otg.c passes the STM32 unique ID as 24 hex digits.
 * serial：1..24 个字符（A-Z、0-9）；Bulk-Only 规范要求至少 12 位十六进制数字。
 * usb_otg.c 传入的是 24 位十六进制形式的 STM32 唯一 ID。 */
void usb_std_init(const char *serial);

/* Decode one SETUP packet (8 bytes, little endian) and say what to do.
 * st is read for GET_STATUS / GET_CONFIGURATION; it is not changed here.
 * 解析一个 SETUP 包（8 字节，小端序）并给出要执行的操作。处理 GET_STATUS /
 * GET_CONFIGURATION 时会读取 st；此处不会修改它。 */
void usb_std_setup(const uint8_t setup[8], const usb_std_state_t *st, usb_ctrl_t *out);

#endif
