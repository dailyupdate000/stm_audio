/* usb_std.c -- see usb_std.h
 * usb_std.c —— 见 usb_std.h
 *
 * A SETUP packet is 8 bytes:
 *     [0] bmRequestType  bit7 = direction (1 = device->host),
 *                        bits6..5 = type (0 standard, 1 class, 2 vendor),
 *                        bits4..0 = recipient (0 device, 1 interface, 2 endpoint)
 *     [1] bRequest   [2..3] wValue   [4..5] wIndex   [6..7] wLength
 * SETUP 包长 8 字节：[0] bmRequestType 中 bit7 = 方向（1 = 设备->主机），
 * bits6..5 = 类型（0 标准，1 类，2 厂商），bits4..0 = 接收者（0 设备，1 接口，
 * 2 端点）；其后依次为 [1] bRequest、[2..3] wValue、[4..5] wIndex、[6..7] wLength。
 *
 * Supported (everything else is STALLed, which is the correct USB answer to
 * an unknown request; the OS then simply stops asking):
 *   standard: GET_STATUS, CLEAR_FEATURE / SET_FEATURE (endpoint halt),
 *             SET_ADDRESS, GET_DESCRIPTOR (device, configuration, string),
 *             GET/SET_CONFIGURATION, GET/SET_INTERFACE
 *   class   : Bulk-Only Mass Storage Reset (0xFF), Get Max LUN (0xFE)
 * DEVICE_QUALIFIER is STALLed on purpose: a full-speed-only device must do
 * that (USB 2.0 9.6.2), and it tells the host not to try high speed.
 * 支持的请求（其他一律回复 STALL，这是 USB 对未知请求的正确应答；
 * 操作系统随后就不会再询问）：
 *   标准请求：GET_STATUS、CLEAR_FEATURE / SET_FEATURE（端点停止 halt）、
 *             SET_ADDRESS、GET_DESCRIPTOR（设备、配置、字符串描述符）、
 *             GET/SET_CONFIGURATION、GET/SET_INTERFACE
 *   类请求  ：Bulk-Only Mass Storage Reset（0xFF）、Get Max LUN（0xFE）
 * DEVICE_QUALIFIER 被有意回复 STALL：仅支持全速的设备必须这样做
 * （USB 2.0 9.6.2），这也告诉主机不要尝试高速模式。
 *
 * HINT: if Windows shows "Device descriptor request failed", the problem is
 *       in usb_otg.c (EP0 FIFO handling) or the 48 MHz clock, not here: this
 *       file is covered by the host unit tests.
 * 提示：如果 Windows 显示 "Device descriptor request failed"，问题出在
 *       usb_otg.c（EP0 FIFO 处理）或 48 MHz 时钟，而不在这里：
 *       本文件已被主机端单元测试覆盖。
 *
 * Why a separate file: this is pure logic (8 bytes in, a decision out) with
 * no registers, so tests/host/test_usb.c can feed it real SETUP packets on a
 * PC. usb_otg.c applies the decision to the hardware.
 * 为什么单独成文件：这里是纯逻辑（输入 8 字节，输出一个决策），不涉及寄存器，
 * 因此 tests/host/test_usb.c 可以在 PC 上向它输入真实的 SETUP 包。
 * usb_otg.c 负责把决策应用到硬件上。
 *
 * Sources (docs/datasheets/, page = PDF page):
 *   USB_2.0_specification.pdf  chapter 9: requests 9.4 (p. 278), table 9-4
 *     request codes, GET_STATUS 9.4.5 (p. 282), descriptors 9.6 (p. 289)
 *   USB_MSC_Bulk_Only_Transport_1.0.pdf  class requests 3.1 / 3.2 (p. 7),
 *     descriptors 4.1-4.4 (pp. 9-12)
 *   USB_MSC_Specification_Overview_1.4.pdf  subclass 06h (p. 11),
 *     protocol 50h (p. 12)
 * More: docs/usb_drive.md section 6.
 * 参考资料（位于 docs/datasheets/，页码 = PDF 页码）：
 *   USB_2.0_specification.pdf 第 9 章：请求 9.4（p. 278），表 9-4 请求码，
 *     GET_STATUS 9.4.5（p. 282），描述符 9.6（p. 289）
 *   USB_MSC_Bulk_Only_Transport_1.0.pdf：类请求 3.1 / 3.2（p. 7），
 *     描述符 4.1-4.4（pp. 9-12）
 *   USB_MSC_Specification_Overview_1.4.pdf：子类 06h（p. 11），协议 50h（p. 12）
 * 更多内容：docs/usb_drive.md 第 6 节。
 */
#include "usb_std.h"
#include <string.h>

/* bmRequestType fields */
/* bmRequestType 各字段 */
#define RT_DIR_IN       0x80u
#define RT_TYPE(x)      (((x) >> 5) & 3u)
#define RT_RECIP(x)     ((x) & 0x1Fu)
#define TYPE_STD        0u
#define TYPE_CLASS      1u
#define RECIP_DEVICE    0u
#define RECIP_IFACE     1u
#define RECIP_EP        2u

/* standard bRequest codes (USB 2.0 table 9-4) */
/* 标准 bRequest 请求码（USB 2.0 表 9-4） */
#define GET_STATUS          0x00u
#define CLEAR_FEATURE       0x01u
#define SET_FEATURE         0x03u
#define SET_ADDRESS         0x05u
#define GET_DESCRIPTOR      0x06u
#define GET_CONFIGURATION   0x08u
#define SET_CONFIGURATION   0x09u
#define GET_INTERFACE       0x0Au
#define SET_INTERFACE       0x0Bu
#define FEAT_ENDPOINT_HALT  0x00u

/* Mass storage Bulk-Only class requests (BOT 1.0 section 3) */
/* 大容量存储 Bulk-Only 类请求（BOT 1.0 第 3 节） */
#define MSC_GET_MAX_LUN     0xFEu
#define MSC_RESET           0xFFu

/* descriptor types */
/* 描述符类型 */
#define DT_DEVICE           1u
#define DT_CONFIG           2u
#define DT_STRING           3u

#define LO(x) (uint8_t)((x) & 0xFFu)
#define HI(x) (uint8_t)(((x) >> 8) & 0xFFu)

/* Device descriptor (USB 2.0 9.6.1, p. 289): who we are. The host reads it
 * first, at address 0, often asking for only 8 or 64 bytes.
 * 设备描述符（USB 2.0 9.6.1，p. 289）：说明“我们是谁”。主机最先在地址 0
 * 上读取它，通常只请求 8 或 64 字节。 */
static const uint8_t k_dev_desc[18] = {
    18, DT_DEVICE,
    0x00, 0x02,                 /* bcdUSB 2.00 */
    0x00, 0x00, 0x00,           /* class/subclass/protocol: defined by the interface / 类/子类/协议：由接口定义 */
    USB_EP0_SIZE,
    LO(USB_VID), HI(USB_VID), LO(USB_PID), HI(USB_PID),
    0x00, 0x02,                 /* bcdDevice 2.00 (firmware 2.x) / bcdDevice 2.00（固件 2.x） */
    1, 2, 3,                    /* string indexes: manufacturer, product, serial / 字符串索引：厂商、产品、序列号 */
    1                           /* one configuration / 一个配置 */
};

/* Configuration descriptor + everything below it, sent as one block
 * (USB 2.0 9.6.3, p. 292): 9 bytes configuration, 9 interface, 7 + 7 for
 * the two endpoints = 32. The host first asks for 9 bytes to learn
 * wTotalLength, then for all 32.
 * 配置描述符及其下属的所有描述符，作为一个整体发送（USB 2.0 9.6.3，p. 292）：
 * 配置 9 字节、接口 9 字节、两个端点各 7 字节，共 32 字节。主机先请求 9 字节
 * 以获知 wTotalLength，然后再请求全部 32 字节。 */
#define CFG_TOTAL 32u
static const uint8_t k_cfg_desc[CFG_TOTAL] = {
    /* configuration */
    /* 配置 */
    9, DT_CONFIG, LO(CFG_TOTAL), HI(CFG_TOTAL),
    1,                          /* one interface / 一个接口 */
    1,                          /* bConfigurationValue */
    0,                          /* no string / 无字符串 */
    0xC0,                       /* self-powered (battery) ... / 自供电（电池）…… */
    250,                        /* ... but the charger takes up to 500 mA (2 mA units) / ……但充电器最多取用 500 mA（单位 2 mA） */
    /* USB 2.0 9.6.3 (p. 293): "A device configuration that uses power from
     * the bus and a local source reports a non-zero value in bMaxPower ...
     * and sets D6." That is us: battery + charging from VBUS.
     * USB 2.0 9.6.3（p. 293）："A device configuration that uses power from
     * the bus and a local source reports a non-zero value in bMaxPower ...
     * and sets D6."（同时使用总线和本地电源的设备配置应在 bMaxPower 中报告
     * 非零值……并置位 D6。）我们正是如此：电池供电 + 从 VBUS 充电。 */
    /* interface 0: mass storage, SCSI transparent, Bulk-Only
     * length, type 4, number 0, alt setting 0, 2 endpoints,
     * class 08h mass storage, subclass 06h SCSI transparent command set,
     * protocol 50h Bulk-Only (BBB), no string
     * 接口 0：大容量存储，SCSI 透明命令集，Bulk-Only。
     * 依次为：长度、类型 4、接口号 0、备用设置 0、2 个端点、
     * 类 08h 大容量存储、子类 06h SCSI 透明命令集、
     * 协议 50h Bulk-Only（BBB）、无字符串 */
    9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
    /* EP1 IN bulk 64: length, type 5, address 0x81, attributes 2 = bulk,
     * max packet 64 (little-endian), interval 0 (unused for bulk)
     * EP1 IN 批量 64：长度、类型 5、地址 0x81、属性 2 = 批量，
     * 最大包长 64（小端），间隔 0（批量传输不使用） */
    7, 5, USB_EP_MSC_IN, 0x02, LO(USB_BULK_SIZE), HI(USB_BULK_SIZE), 0,
    /* EP1 OUT bulk 64: address 0x01 */
    /* EP1 OUT 批量 64：地址 0x01 */
    7, 5, USB_EP_MSC_OUT, 0x02, LO(USB_BULK_SIZE), HI(USB_BULK_SIZE), 0,
};

/* String 0 is not text but the list of languages (USB 2.0 9.6.7, p. 301):
 * 0409h = English (US). Strings 1..3 are UTF-16LE text, built on demand.
 * 字符串 0 不是文本，而是语言列表（USB 2.0 9.6.7，p. 301）：
 * 0409h = 英语（美国）。字符串 1..3 是 UTF-16LE 文本，按需生成。 */
static const uint8_t k_lang[4] = { 4, DT_STRING, 0x09, 0x04 };   /* English (US) / 英语（美国） */
static const char   *const k_strings[3] = { "AudioBuddy", "AudioBuddy SD card", 0 /* serial / 序列号 */ };

static char    s_serial[25] = "000000000000";
static uint8_t s_str[2 + 2 * 24];      /* UTF-16LE string descriptor being sent / 正在发送的 UTF-16LE 字符串描述符 */
static uint8_t s_two[2];               /* GET_STATUS / GET_CONFIGURATION / GET_INTERFACE reply / GET_STATUS / GET_CONFIGURATION / GET_INTERFACE 的应答 */

/* Set the serial number string (24 hex digits of the chip ID, from
 * usb_init()). The computer uses it to recognise the same device on the next
 * plug-in (BOT 4.1.1: its last 12 digits must be unique per VID/PID).
 * 设置序列号字符串（芯片 ID 的 24 位十六进制数字，由 usb_init() 传入）。
 * 电脑用它在下次插入时识别出同一台设备（BOT 4.1.1：其最后 12 位
 * 在同一 VID/PID 下必须唯一）。 */
void usb_std_init(const char *serial)
{
    if (!serial || !serial[0]) return;
    strncpy(s_serial, serial, sizeof s_serial - 1u);
    s_serial[sizeof s_serial - 1u] = 0;
}

/* ASCII -> USB string descriptor (UTF-16LE), at most 24 characters. */
/* ASCII -> USB 字符串描述符（UTF-16LE），最多 24 个字符。 */
static uint16_t make_string(const char *s)
{
    uint16_t n = 0;
    while (s[n] && n < 24u) {
        s_str[2u + 2u * n] = (uint8_t)s[n];
        s_str[3u + 2u * n] = 0;
        n++;
    }
    s_str[0] = (uint8_t)(2u + 2u * n);
    s_str[1] = DT_STRING;
    return s_str[0];
}

/* Answer with a data stage. wLength is the most the host will accept;
 * sending fewer bytes is normal (the short packet ends the transfer).
 * 以数据阶段作答。wLength 是主机能接受的最大字节数；
 * 发送更少的字节是正常的（短包会结束本次传输）。 */
static void reply(usb_ctrl_t *o, const uint8_t *d, uint16_t len, uint16_t wlength)
{
    o->kind = USBC_DATA_IN;
    o->data = d;
    o->len  = len < wlength ? len : wlength;   /* never send more than asked / 绝不发送多于请求的字节数 */
}

/* Endpoint addresses a request may name besides EP0. */
/* 除 EP0 之外，请求中可以指定的端点地址。 */
static int valid_ep(uint8_t ep) { return ep == USB_EP_MSC_IN || ep == USB_EP_MSC_OUT; }

/* GET_DESCRIPTOR (USB 2.0 9.4.3, p. 281): wValue high byte = type,
 * low byte = index. Anything we do not have is answered with a STALL.
 * GET_DESCRIPTOR（USB 2.0 9.4.3，p. 281）：wValue 高字节 = 类型，
 * 低字节 = 索引。我们没有的描述符一律以 STALL 应答。 */
static void get_descriptor(uint16_t wvalue, uint16_t wlength, usb_ctrl_t *o)
{
    uint8_t type = HI(wvalue), index = LO(wvalue);
    if (type == DT_DEVICE) reply(o, k_dev_desc, sizeof k_dev_desc, wlength);
    else if (type == DT_CONFIG && index == 0) reply(o, k_cfg_desc, sizeof k_cfg_desc, wlength);
    else if (type == DT_STRING) {
        if (index == 0) reply(o, k_lang, sizeof k_lang, wlength);
        else if (index <= 3u) reply(o, s_str, make_string(index == 3u ? s_serial : k_strings[index - 1u]), wlength);
        /* other indexes (e.g. 0xEE, the Microsoft OS string): stall */
        /* 其他索引（例如 0xEE，即 Microsoft OS 字符串）：STALL */
    }
    /* DEVICE_QUALIFIER (6), OTHER_SPEED_CONFIG (7), BOS (15), ...: stall */
    /* DEVICE_QUALIFIER（6）、OTHER_SPEED_CONFIG（7）、BOS（15）等：STALL */
}

/* Standard requests (USB 2.0 9.4, p. 278). Every request is checked for the
 * exact bmRequestType / wValue / wIndex / wLength the spec allows; anything
 * else is a "request error" = STALL (9.2.7, p. 275). Returning without
 * touching *o means STALL (usb_std_setup cleared it).
 * 标准请求（USB 2.0 9.4，p. 278）。每个请求都会严格检查规范允许的
 * bmRequestType / wValue / wIndex / wLength；其他情况均为“请求错误” = STALL
 * （9.2.7，p. 275）。不修改 *o 直接返回即表示 STALL（usb_std_setup 已将其清零）。 */
static void standard(const uint8_t *p, uint16_t wvalue, uint16_t windex, uint16_t wlength,
                     const usb_std_state_t *st, usb_ctrl_t *o)
{
    uint8_t rt = p[0], req = p[1], recip = RT_RECIP(rt);
    uint8_t ep = LO(windex);

    switch (req) {
    case GET_STATUS:
        if (!(rt & RT_DIR_IN) || wlength < 2u) return;
        s_two[0] = 0; s_two[1] = 0;
        if (recip == RECIP_DEVICE) s_two[0] = 1u;                      /* bit0: self-powered / bit0：自供电 */
        else if (recip == RECIP_EP) {
            if (ep == 0x00u || ep == 0x80u) s_two[0] = 0;
            else if (!st->config || !valid_ep(ep)) return;
            else s_two[0] = (uint8_t)(ep == USB_EP_MSC_IN ? st->halt_in : st->halt_out);
        } else if (recip == RECIP_IFACE) {
            if (!st->config || windex != 0) return;
        } else return;
        reply(o, s_two, 2, wlength);
        return;

    case CLEAR_FEATURE:
    case SET_FEATURE:
        if (rt & RT_DIR_IN || wlength) return;
        if (recip == RECIP_EP && wvalue == FEAT_ENDPOINT_HALT) {
            if (ep == 0x00u || ep == 0x80u) {               /* EP0 halt: allowed, nothing to keep / EP0 halt：允许，无需保存状态 */
                o->kind = USBC_STATUS;
                return;
            }
            if (!st->config || !valid_ep(ep)) return;
            o->kind = USBC_STATUS;
            o->action = req == CLEAR_FEATURE ? USBA_CLEAR_HALT : USBA_SET_HALT;
            o->arg = ep;
            return;
        }
        if (recip == RECIP_DEVICE && wvalue == 1u && req == CLEAR_FEATURE) {   /* remote wakeup: not used / 远程唤醒：未使用 */
            o->kind = USBC_STATUS;
            return;
        }
        return;                                             /* TEST_MODE etc.: stall / TEST_MODE 等：STALL */

    case SET_ADDRESS:
        if (rt != 0x00u || wvalue > 127u || windex || wlength) return;
        o->kind = USBC_STATUS;
        o->action = USBA_SET_ADDRESS;
        o->arg = (uint8_t)wvalue;
        return;

    case GET_DESCRIPTOR:
        if (!(rt & RT_DIR_IN)) return;
        get_descriptor(wvalue, wlength, o);
        return;

    case GET_CONFIGURATION:
        if (rt != 0x80u || wlength < 1u) return;
        s_two[0] = st->config;
        reply(o, s_two, 1, wlength);
        return;

    case SET_CONFIGURATION:
        if (rt != 0x00u || wvalue > 1u || wlength) return;
        o->kind = USBC_STATUS;
        o->action = USBA_SET_CONFIG;
        o->arg = (uint8_t)wvalue;
        return;

    case GET_INTERFACE:
        if (rt != 0x81u || !st->config || windex || wlength < 1u) return;
        s_two[0] = 0;                                       /* only alternate setting 0 exists / 只存在备用设置 0 */
        reply(o, s_two, 1, wlength);
        return;

    case SET_INTERFACE:
        if (rt != 0x01u || !st->config || windex || wvalue || wlength) return;
        o->kind = USBC_STATUS;
        return;

    default:
        return;
    }
}

/* Entry point, called by the OTG interrupt for every SETUP packet.
 * Class requests (BOT 3.1 / 3.2, p. 7) are only accepted once configured
 * and addressed to interface 0:
 *   Get Max LUN (A1h, FEh): one byte, 0 = one drive (LUN 0)
 *   Bulk-Only Mass Storage Reset (21h, FFh): restart the BOT state machine
 * 入口函数，OTG 中断对每个 SETUP 包调用它。
 * 类请求（BOT 3.1 / 3.2，p. 7）仅在设备已配置且目标为接口 0 时才被接受：
 *   Get Max LUN（A1h, FEh）：一个字节，0 = 一个驱动器（LUN 0）
 *   Bulk-Only Mass Storage Reset（21h, FFh）：重启 BOT 状态机 */
void usb_std_setup(const uint8_t setup[8], const usb_std_state_t *st, usb_ctrl_t *out)
{
    uint16_t wvalue  = (uint16_t)(setup[2] | (setup[3] << 8));
    uint16_t windex  = (uint16_t)(setup[4] | (setup[5] << 8));
    uint16_t wlength = (uint16_t)(setup[6] | (setup[7] << 8));
    uint8_t  rt = setup[0];

    memset(out, 0, sizeof *out);                            /* default: stall, no action / 默认：STALL，无动作 */

    if (RT_TYPE(rt) == TYPE_STD) {
        standard(setup, wvalue, windex, wlength, st, out);
    } else if (RT_TYPE(rt) == TYPE_CLASS && RT_RECIP(rt) == RECIP_IFACE && windex == 0 && st->config) {
        if (setup[1] == MSC_GET_MAX_LUN && rt == 0xA1u && wvalue == 0 && wlength >= 1u) {
            s_two[0] = 0;                                   /* one logical unit: LUN 0 / 一个逻辑单元：LUN 0 */
            reply(out, s_two, 1, wlength);
        } else if (setup[1] == MSC_RESET && rt == 0x21u && wvalue == 0 && wlength == 0) {
            out->kind = USBC_STATUS;
            out->action = USBA_MSC_RESET;
        }
    }
    /* A request with a host->device data stage (wLength > 0, direction OUT)
     * is never accepted above, so EP0 never has to receive data.
     * 带有主机->设备数据阶段的请求（wLength > 0，方向 OUT）在上面永远不会被接受，
     * 因此 EP0 永远不需要接收数据。 */
}
