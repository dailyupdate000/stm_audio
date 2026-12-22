/*
 * test_hid.c -- PC tests for USB keyboard / mouse support (drv/usb_hid.c).
 *
 * The STM32 host-channel driver (drv/usb_host.c) is replaced by a fake USB
 * device. It answers control requests from its descriptors the way a real
 * keyboard, mouse or wireless receiver does (address 0 until SET_ADDRESS,
 * optional STALLs), and plays queued reports on its interrupt endpoints
 * (NAK when there is nothing new). Every SETUP packet is logged, so the
 * tests can check the exact enumeration sequence of usb_hid.c.
 * test_hid.c —— USB 键盘 / 鼠标支持（drv/usb_hid.c）的 PC 端测试。
 *
 * STM32 主机通道驱动（drv/usb_host.c）被一个模拟 USB 设备替代。它像真实的键盘、
 * 鼠标或无线接收器那样，根据自己的描述符（descriptor）应答控制请求（在 SET_ADDRESS
 * 之前地址为 0，可选地返回 STALL），并在其中断端点（endpoint）上依次发送排队的报告
 * （没有新数据时返回 NAK）。每个 SETUP 包都会被记录，因此测试可以检查 usb_hid.c
 * 的精确枚举顺序。
 *
 * Descriptors used:
 *   - the boot keyboard / boot mouse report descriptors printed in HID 1.11
 *     appendix B.1 / B.2 (docs/datasheets/USB_HID_1.11_specification.pdf
 *     pp. 69-71)
 *   - a common 3-button wheel mouse (no report ID)
 *   - a wireless-receiver style mouse: report ID 2, 16 buttons, 12-bit X/Y,
 *     wheel and horizontal pan (the layout used by many 2.4 GHz receivers)
 * 使用的描述符：
 *   - HID 1.11 附录 B.1 / B.2 中给出的 boot 键盘 / boot 鼠标报告描述符
 *     （docs/datasheets/USB_HID_1.11_specification.pdf pp. 69-71）
 *   - 常见的三键滚轮鼠标（没有 report ID）
 *   - 无线接收器式鼠标：report ID 2，16 个按键，12 位 X/Y，滚轮和水平滚动（pan）
 *     （许多 2.4 GHz 接收器使用这种布局）
 *
 * Not covered here (needs the board): OTG_FS registers, port reset, low
 * speed timing, real devices. docs/usb_keyboard.md section 9 lists the
 * bench checks.
 * 这里不覆盖（需要实际电路板）：OTG_FS 寄存器、端口复位、低速时序、真实设备。
 * docs/usb_keyboard.md 第 9 节列出了台架检查项目。
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "usb_hid.h"

static int *s_pass, *s_fail;
#define CHECK(cond, ...) do { if (cond) (*s_pass)++; else { (*s_fail)++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------ descriptors */
/* HID 1.11 appendix B.1 boot keyboard report descriptor */
/* HID 1.11 附录 B.1 boot 键盘报告描述符 */
static const uint8_t k_rd_kbd[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x75, 0x01, 0x95, 0x08, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7,
    0x15, 0x00, 0x25, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01, 0x95, 0x06,
    0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
};
/* HID 1.11 appendix B.2 boot mouse report descriptor */
/* HID 1.11 附录 B.2 boot 鼠标报告描述符 */
static const uint8_t k_rd_boot_mouse[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x95, 0x03, 0x75, 0x01, 0x05, 0x09,
    0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
    0x75, 0x08, 0x95, 0x02, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x81, 0x06,
    0xC0, 0xC0,
};
/* 3 buttons + X + Y + wheel, 4-byte report, no report ID */
/* 3 个按键 + X + Y + 滚轮，4 字节报告，没有 report ID */
static const uint8_t k_rd_wheel_mouse[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
    0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03,
    0x81, 0x06, 0xC0, 0xC0,
};
/* wireless-receiver style: report ID 2, 16 buttons, 12-bit X/Y, wheel, AC Pan
 * report: 02 | buttons 16 bits | X 12 | Y 12 | wheel 8 | pan 8  (9 bytes)
 * 无线接收器式：report ID 2，16 个按键，12 位 X/Y，滚轮，AC Pan（水平滚动）。
 * 报告布局见上一行：ID 02 | 按键 16 位 | X 12 | Y 12 | 滚轮 8 | pan 8（共 9 字节）。 */
static const uint8_t k_rd_rx_mouse[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01,
    0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x95, 0x10, 0x75, 0x01, 0x81, 0x02, 0x05, 0x01, 0x16, 0x01,
    0xF8, 0x26, 0xFF, 0x07, 0x75, 0x0C, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x06, 0x15, 0x81,
    0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81, 0x06, 0x05, 0x0C, 0x0A, 0x38, 0x02, 0x95,
    0x01, 0x81, 0x06, 0xC0, 0xC0,
};
/* a vendor HID interface (e.g. the receiver's pairing channel): no mouse */
/* 厂商自定义 HID 接口（例如接收器的配对通道）：不是鼠标 */
static const uint8_t k_rd_vendor[] = {
    0x06, 0x00, 0xFF, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x10, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x26,
    0xFF, 0x00, 0x09, 0x01, 0x81, 0x00, 0x09, 0x01, 0x91, 0x00, 0xC0,
};

/* device descriptor: class 0 (per interface), mps0, VID, PID */
/* 设备描述符：class 0（由各接口定义类别）、mps0、VID、PID */
static void dev_desc(uint8_t *d, uint8_t cls, uint8_t mps0, uint16_t vid, uint16_t pid)
{
    const uint8_t t[18] = { 18, 1, 0x10, 0x01, cls, 0, 0, mps0, (uint8_t)vid, (uint8_t)(vid >> 8),
                            (uint8_t)pid, (uint8_t)(pid >> 8), 0x00, 0x01, 1, 2, 0, 1 };
    memcpy(d, t, 18);
}

/* configuration builder: config 9 bytes, then interface + HID + endpoint per call */
/* 配置描述符构造器：先是 9 字节的配置描述符，之后每次调用追加 接口 + HID + 端点 */
static uint8_t  g_cfg[256];
static uint16_t g_cfg_len;
static void cfg_begin(void)
{
    const uint8_t c[9] = { 9, 2, 0, 0, 0, 1, 0, 0xA0, 50 };     /* wTotalLength patched in cfg_end / wTotalLength 在 cfg_end 中填写 */
    memcpy(g_cfg, c, 9);
    g_cfg_len = 9;
}
static void cfg_iface(uint8_t num, uint8_t alt, uint8_t cls, uint8_t sub, uint8_t proto, uint16_t rdlen, uint8_t ep, uint8_t mps, uint8_t ival)
{
    const uint8_t i[9] = { 9, 4, num, alt, 1, cls, sub, proto, 0 };
    const uint8_t h[9] = { 9, 0x21, 0x11, 0x01, 0, 1, 0x22, (uint8_t)rdlen, (uint8_t)(rdlen >> 8) };
    const uint8_t e[7] = { 7, 5, (uint8_t)(0x80u | ep), 3, mps, 0, ival };
    memcpy(g_cfg + g_cfg_len, i, 9); g_cfg_len += 9;
    if (cls == 3) { memcpy(g_cfg + g_cfg_len, h, 9); g_cfg_len += 9; }
    memcpy(g_cfg + g_cfg_len, e, 7); g_cfg_len += 7;
    g_cfg[4]++;                                                 /* bNumInterfaces */
}
static void cfg_end(void) { g_cfg[2] = (uint8_t)g_cfg_len; g_cfg[3] = (uint8_t)(g_cfg_len >> 8); }

/* ------------------------------------------------------------ fake device */
#define LOG_MAX 32
#define QMAX    16
static struct {
    uint8_t  dev[18];
    const uint8_t *rdesc[4]; uint16_t rdesc_len[4];
    uint8_t  addr, config, protocol[4], idle_set[4];
    int      dead;                      /* never answers / 从不应答 */
    int      stall_rdesc, stall_proto, stall_idle;
    uint8_t  log[LOG_MAX][8]; int nlog;
    uint8_t  log_addr[LOG_MAX], log_mps0[LOG_MAX];
    /* control transfer in flight */
    /* 正在进行的控制传输 */
    int      c_busy, c_res; uint16_t c_got; uint8_t c_pend_addr;
    /* interrupt pipes */
    /* 中断管道 */
    uint8_t  p_ep[2], p_dev[2], p_open[2]; uint8_t *p_buf[2]; int p_busy[2];
    /* queued reports per endpoint 1..3 */
    /* 端点 1..3 各自排队的报告 */
    uint8_t  q[4][QMAX][16]; uint8_t q_len[4][QMAX]; int q_n[4], q_r[4];
    int      intr_polls;
} F;

static void fake_reset(void) { memset(&F, 0, sizeof F); }

static void queue_report(uint8_t ep, const uint8_t *r, uint8_t n)
{
    int k = F.q_n[ep]++ % QMAX;
    memcpy(F.q[ep][k], r, n);
    F.q_len[ep][k] = n;
}

void usbh_ctrl_start(uint8_t dev, uint8_t mps0, const uint8_t setup[8], uint8_t *data)
{
    if (F.nlog < LOG_MAX) { memcpy(F.log[F.nlog], setup, 8); F.log_addr[F.nlog] = dev; F.log_mps0[F.nlog] = mps0; F.nlog++; }
    F.c_busy = 1; F.c_got = 0; F.c_pend_addr = 0;
    if (F.dead || dev != F.addr) { F.c_res = UH_ERR; return; }     /* nobody at that address / 该地址上没有设备 */
    uint8_t bm = setup[0], req = setup[1];
    uint16_t val = (uint16_t)(setup[2] | (setup[3] << 8)), idx = (uint16_t)(setup[4] | (setup[5] << 8));
    uint16_t len = (uint16_t)(setup[6] | (setup[7] << 8));
    F.c_res = UH_OK;
    if (bm == 0x80 && req == 6 && val == 0x0100) {
        F.c_got = len < 18 ? len : 18; memcpy(data, F.dev, F.c_got);
    } else if (bm == 0x80 && req == 6 && val == 0x0200) {
        F.c_got = len < g_cfg_len ? len : g_cfg_len; memcpy(data, g_cfg, F.c_got);
    } else if (bm == 0x00 && req == 5) {
        F.c_pend_addr = (uint8_t)val;                           /* takes effect after the status stage / 在状态阶段之后生效 */
    } else if (bm == 0x00 && req == 9) {
        F.config = (uint8_t)val;
    } else if (bm == 0x21 && req == 0x0B && idx < 4) {
        if (F.stall_proto) F.c_res = UH_STALL; else F.protocol[idx] = (uint8_t)(val + 1);   /* 1 boot, 2 report / 1 = boot 协议，2 = report 协议 */
    } else if (bm == 0x21 && req == 0x0A && idx < 4) {
        if (F.stall_idle) F.c_res = UH_STALL; else F.idle_set[idx] = 1;
    } else if (bm == 0x81 && req == 6 && val == 0x2200 && idx < 4 && F.rdesc[idx] && !F.stall_rdesc) {
        F.c_got = len < F.rdesc_len[idx] ? len : F.rdesc_len[idx]; memcpy(data, F.rdesc[idx], F.c_got);
    } else {
        F.c_res = UH_STALL;
    }
}

int usbh_ctrl_poll(uint16_t *got)
{
    if (!F.c_busy) return UH_ERR;
    if (F.c_busy == 1) { F.c_busy = 2; return UH_BUSY; }        /* takes one more pass, like the real bus / 像真实总线一样，需要再轮询一次 */
    F.c_busy = 0;
    if (F.c_pend_addr) F.addr = F.c_pend_addr;
    *got = F.c_got;
    return F.c_res;
}

void usbh_intr_open(uint8_t pipe, uint8_t dev, uint8_t ep, uint8_t mps)
{
    (void)mps;
    F.p_ep[pipe] = ep; F.p_dev[pipe] = dev; F.p_open[pipe] = 1; F.p_busy[pipe] = 0;
}
void usbh_intr_start(uint8_t pipe, uint8_t *buf) { F.p_buf[pipe] = buf; F.p_busy[pipe] = 1; }
int usbh_intr_poll(uint8_t pipe, uint16_t *got)
{
    if (!F.p_open[pipe] || !F.p_busy[pipe]) return UH_ERR;
    F.p_busy[pipe] = 0;
    F.intr_polls++;
    if (F.dead || F.p_dev[pipe] != F.addr || !F.config) return UH_ERR;
    uint8_t ep = F.p_ep[pipe];
    if (ep > 3 || F.q_r[ep] == F.q_n[ep]) return UH_NAK;
    int k = F.q_r[ep]++ % QMAX;
    memcpy(F.p_buf[pipe], F.q[ep][k], F.q_len[ep][k]);
    *got = F.q_len[ep][k];
    return UH_OK;
}
void usbh_xfer_abort(void) { F.c_busy = 0; F.p_busy[0] = F.p_busy[1] = 0; }

/* ------------------------------------------------------------ helpers */
static uint32_t g_now = 1000;
static void run_ms(uint32_t ms) { for (uint32_t i = 0; i < ms * 2u; i++) { hid_poll(g_now); if (i & 1u) g_now++; } }

static int next_ev(hid_event_t *e) { return hid_get_event(e); }
static int drain(void) { hid_event_t e; int n = 0; while (hid_get_event(&e)) n++; return n; }

static int log_has(uint8_t bm, uint8_t req, uint16_t val, uint16_t idx)
{
    for (int i = 0; i < F.nlog; i++)
        if (F.log[i][0] == bm && F.log[i][1] == req && (F.log[i][2] | (F.log[i][3] << 8)) == val && (F.log[i][4] | (F.log[i][5] << 8)) == idx) return 1;
    return 0;
}

/* ------------------------------------------------------------ tests */
static void test_parsers(void)
{
    hid_mouse_map_t m;
    printf("hid parsers\n");

    CHECK(hid_parse_mouse(k_rd_boot_mouse, sizeof k_rd_boot_mouse, &m) == 1, "boot mouse descriptor not understood");
    CHECK(m.report_id == 0 && m.btn_bit[0] == 0 && m.btn_bit[1] == 1 && m.btn_bit[2] == 2 && m.btn_bit[3] == 0xFFFF,
          "boot mouse buttons %u %u %u %u", m.btn_bit[0], m.btn_bit[1], m.btn_bit[2], m.btn_bit[3]);
    CHECK(m.x_bit == 8 && m.x_size == 8 && m.y_bit == 16 && m.y_size == 8 && m.w_size == 0,
          "boot mouse X %u/%u Y %u/%u W %u", m.x_bit, m.x_size, m.y_bit, m.y_size, m.w_size);

    CHECK(hid_parse_mouse(k_rd_wheel_mouse, sizeof k_rd_wheel_mouse, &m) == 1, "wheel mouse");
    CHECK(m.x_bit == 8 && m.y_bit == 16 && m.w_bit == 24 && m.w_size == 8, "wheel mouse X %u Y %u W %u/%u", m.x_bit, m.y_bit, m.w_bit, m.w_size);

    CHECK(hid_parse_mouse(k_rd_rx_mouse, sizeof k_rd_rx_mouse, &m) == 1, "receiver mouse");
    CHECK(m.report_id == 2 && m.btn_bit[0] == 0 && m.btn_bit[4] == 4, "receiver: id %u, buttons at %u..%u", m.report_id, m.btn_bit[0], m.btn_bit[4]);
    CHECK(m.x_bit == 16 && m.x_size == 12 && m.y_bit == 28 && m.y_size == 12 && m.w_bit == 40 && m.w_size == 8,
          "receiver: X %u/%u Y %u/%u W %u/%u", m.x_bit, m.x_size, m.y_bit, m.y_size, m.w_bit, m.w_size);

    CHECK(hid_parse_mouse(k_rd_kbd, sizeof k_rd_kbd, &m) == 0, "a keyboard is not a mouse");
    CHECK(hid_parse_mouse(k_rd_vendor, sizeof k_rd_vendor, &m) == 0, "a vendor interface is not a mouse");
    CHECK(hid_parse_mouse(k_rd_rx_mouse, 20, &m) == 0, "truncated descriptor must not give a mouse");

    hid_boot_mouse_map(&m);
    CHECK(m.ok && m.x_bit == 8 && m.y_bit == 16 && m.w_size == 0, "boot map");

    /* config parser: keyboard + mouse + vendor + a non-HID interface + alt setting */
    /* 配置解析器：键盘 + 鼠标 + 厂商接口 + 一个非 HID 接口 + 备用设置（alt setting） */
    cfg_begin();
    cfg_iface(0, 0, 3, 1, 1, sizeof k_rd_kbd, 1, 8, 10);
    cfg_iface(1, 0, 3, 1, 2, sizeof k_rd_rx_mouse, 2, 8, 2);
    cfg_iface(1, 1, 3, 1, 2, 99, 5, 8, 2);                      /* alternate setting: ignored / 备用设置：忽略 */
    cfg_iface(2, 0, 8, 6, 0x50, 0, 3, 64, 0);                   /* mass storage: not HID / 大容量存储：不是 HID */
    cfg_iface(3, 0, 3, 0, 0, sizeof k_rd_vendor, 4, 32, 1);
    cfg_end();
    hid_iface_t f[4]; uint8_t cv = 0;
    int n = hid_parse_config(g_cfg, g_cfg_len, f, 4, &cv);
    CHECK(n == 3 && cv == 1, "config: %d HID interfaces, config %u", n, cv);
    CHECK(f[0].iface == 0 && f[0].protocol == 1 && f[0].ep == 1 && f[0].mps == 8 && f[0].interval == 10 && f[0].rdesc_len == sizeof k_rd_kbd, "config: keyboard");
    CHECK(f[1].iface == 1 && f[1].protocol == 2 && f[1].ep == 2 && f[1].rdesc_len == sizeof k_rd_rx_mouse, "config: mouse (alt 1 must not replace it)");
    CHECK(f[2].iface == 3 && f[2].ep == 4 && f[2].mps == 32, "config: vendor");
    CHECK(hid_parse_config(g_cfg, 34, f, 4, &cv) == 1, "config cut after the keyboard's endpoint: 1 interface");
    CHECK(hid_parse_config(g_cfg, 30, f, 4, &cv) == 0, "config cut inside that endpoint: none");
    uint8_t bad[12] = { 9, 2, 12, 0, 1, 1, 0, 0xA0, 50, 0, 4, 0 };      /* bLength 0 */
    CHECK(hid_parse_config(bad, sizeof bad, f, 4, &cv) == 0, "bLength 0 must stop the walk");
}

static void test_keyboard(void)
{
    hid_event_t e;
    printf("hid keyboard\n");
    fake_reset();
    dev_desc(F.dev, 0, 8, 0x046D, 0xC31C);
    cfg_begin(); cfg_iface(0, 0, 3, 1, 1, sizeof k_rd_kbd, 1, 8, 10); cfg_end();
    F.rdesc[0] = k_rd_kbd; F.rdesc_len[0] = sizeof k_rd_kbd;

    CHECK(hid_state() == HID_ST_NONE, "starts with nothing");
    hid_attach(g_now);
    run_ms(100);
    CHECK(hid_state() == HID_ST_READY, "keyboard not ready: state %d err '%s'", hid_state(), hid_error());
    CHECK(hid_has_keyboard() && !hid_has_mouse(), "keyboard flags");
    CHECK(hid_vid() == 0x046D && hid_pid() == 0xC31C, "VID:PID %04X:%04X", hid_vid(), hid_pid());
    /* enumeration order and addresses */
    /* 枚举顺序和地址 */
    CHECK(F.nlog == 8, "%d control requests (want 8)", F.nlog);
    CHECK(F.log[0][1] == 6 && F.log[0][6] == 8 && F.log_addr[0] == 0 && F.log_mps0[0] == 8, "1st: GET_DESCRIPTOR(8) at address 0");
    CHECK(F.log[1][1] == 5 && F.log[1][2] == 1 && F.log_addr[1] == 0, "2nd: SET_ADDRESS 1");
    CHECK(F.log[2][6] == 18 && F.log_addr[2] == 1, "3rd: full device descriptor at address 1");
    CHECK(F.log[3][3] == 2 && F.log[3][6] == 9, "4th: config head");
    CHECK(F.log[4][3] == 2 && F.log[4][6] == g_cfg_len, "5th: whole config (%u)", F.log[4][6]);
    CHECK(F.log[5][1] == 9 && F.log[5][2] == 1, "6th: SET_CONFIGURATION 1");
    CHECK(F.log[6][0] == 0x21 && F.log[6][1] == 0x0B && F.log[7][1] == 0x0A, "7th/8th: SET_PROTOCOL, SET_IDLE");
    CHECK(F.protocol[0] == 1 && F.idle_set[0], "boot protocol + SET_IDLE");
    CHECK(F.config == 1, "configured");

    /* press 'a', then 'b' too, release 'a', release all */
    /* 按下 'a'，再同时按下 'b'，松开 'a'，然后全部松开 */
    const uint8_t r1[8] = { 0, 0, 0x04 }, r2[8] = { 0, 0, 0x04, 0x05 }, r3[8] = { 0, 0, 0x05 }, r0[8] = { 0 };
    queue_report(1, r1, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_DOWN && e.code == 0x04, "a down (%d %02X)", e.type, e.code);
    queue_report(1, r2, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_DOWN && e.code == 0x05, "b down");
    queue_report(1, r3, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_UP && e.code == 0x04, "a up");
    queue_report(1, r0, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_UP && e.code == 0x05, "b up");
    CHECK(!next_ev(&e), "no extra events");

    /* Shift + Right arrow: the modifier byte travels with the key */
    /* Shift + 右方向键：修饰键字节随按键一起上报 */
    const uint8_t rs[8] = { HID_MOD_LSHIFT, 0, HID_KEY_RIGHT };
    queue_report(1, rs, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_DOWN && e.code == HID_KEY_RIGHT && (e.mods & HID_MOD_SHIFT), "shift+right");
    /* held: auto-repeat after 500 ms, then every 80 ms */
    /* 按住：500 ms 后开始自动重复，之后每 80 ms 一次 */
    run_ms(400);
    CHECK(!next_ev(&e), "no repeat before 500 ms");
    run_ms(120);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_REPEAT && e.code == HID_KEY_RIGHT, "first repeat");
    run_ms(170);
    int reps = 0; while (next_ev(&e)) if (e.type == HID_EV_KEY_REPEAT) reps++;
    CHECK(reps == 2, "%d repeats in 170 ms (want 2)", reps);
    queue_report(1, r0, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_UP && e.code == HID_KEY_RIGHT, "right up");
    run_ms(600);
    CHECK(!next_ev(&e), "no repeat after release");

    /* too many keys: six times ErrorRollOver must not release the held key */
    /* 按键过多：六个 ErrorRollOver 不能导致已按住的键被松开 */
    queue_report(1, r1, 8); run_ms(20); drain();
    const uint8_t ro[8] = { 0, 0, 1, 1, 1, 1, 1, 1 };
    queue_report(1, ro, 8); run_ms(20);
    CHECK(!next_ev(&e), "rollover report ignored");
    queue_report(1, r0, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_UP && e.code == 0x04, "a up after rollover");

    /* polling rate follows bInterval (10 ms): ~10 polls in 100 ms */
    /* 轮询速率遵循 bInterval（10 ms）：100 ms 内约轮询 10 次 */
    F.intr_polls = 0; run_ms(100);
    CHECK(F.intr_polls >= 9 && F.intr_polls <= 11, "%d polls in 100 ms at bInterval 10", F.intr_polls);

    /* unplug */
    /* 拔出 */
    hid_detach();
    CHECK(hid_state() == HID_ST_NONE && !hid_has_keyboard(), "detached");
}

static void test_receiver(void)
{
    hid_event_t e;
    printf("hid wireless receiver (keyboard + mouse + vendor)\n");
    fake_reset();
    dev_desc(F.dev, 0, 32, 0x046D, 0xC534);
    cfg_begin();
    cfg_iface(0, 0, 3, 1, 1, sizeof k_rd_kbd, 1, 8, 8);
    cfg_iface(1, 0, 3, 1, 2, sizeof k_rd_rx_mouse, 2, 20, 2);
    cfg_iface(2, 0, 3, 0, 0, sizeof k_rd_vendor, 3, 32, 1);
    cfg_end();
    F.rdesc[0] = k_rd_kbd; F.rdesc_len[0] = sizeof k_rd_kbd;
    F.rdesc[1] = k_rd_rx_mouse; F.rdesc_len[1] = sizeof k_rd_rx_mouse;
    F.rdesc[2] = k_rd_vendor; F.rdesc_len[2] = sizeof k_rd_vendor;

    hid_attach(g_now);
    run_ms(100);
    CHECK(hid_state() == HID_ST_READY && hid_has_keyboard() && hid_has_mouse(), "receiver: state %d kbd %d mouse %d err '%s'",
          hid_state(), hid_has_keyboard(), hid_has_mouse(), hid_error());
    CHECK(F.log_mps0[3] == 32, "bMaxPacketSize0 32 used after the first request (%u)", F.log_mps0[3]);
    CHECK(log_has(0x81, 6, 0x2200, 1), "mouse report descriptor read");
    CHECK(!log_has(0x81, 6, 0x2200, 2), "third interface not used (only 2 pipes)");
    CHECK(F.protocol[0] == 1 && F.protocol[1] == 2, "keyboard boot, mouse report protocol (%u %u)", F.protocol[0], F.protocol[1]);

    /* left button down, wheel up 1, left up, right click, wheel down 2 */
    /* 左键按下，滚轮向上 1，左键松开，右键单击，滚轮向下 2 */
    uint8_t m1[9] = { 2, 0x01, 0, 0x05, 0x00, 0x00, 0, 0 };     /* X = 5 */
    uint8_t m2[9] = { 2, 0x01, 0, 0, 0, 0, 1, 0 };
    uint8_t m3[9] = { 2, 0x00, 0, 0, 0, 0, 0, 0 };
    uint8_t m4[9] = { 2, 0x02, 0, 0, 0, 0, 0xFE, 0 };           /* right + wheel -2 / 右键 + 滚轮 -2 */
    uint8_t m5[9] = { 2, 0x00, 0, 0, 0, 0, 0, 0 };
    uint8_t other[9] = { 3, 0xFF, 0xFF, 0, 0, 0, 5, 0 };        /* another report ID: ignore / 其他 report ID：忽略 */
    queue_report(2, m1, 9); queue_report(2, m2, 9); queue_report(2, other, 9);
    queue_report(2, m3, 9); queue_report(2, m4, 9); queue_report(2, m5, 9);
    run_ms(60);
    CHECK(next_ev(&e) && e.type == HID_EV_BTN_DOWN && e.code == 1, "left down");
    CHECK(next_ev(&e) && e.type == HID_EV_WHEEL && e.value == 1, "wheel +1 (%d)", e.value);
    CHECK(next_ev(&e) && e.type == HID_EV_BTN_UP && e.code == 1, "left up");
    CHECK(next_ev(&e) && e.type == HID_EV_BTN_DOWN && e.code == 2, "right down");
    CHECK(next_ev(&e) && e.type == HID_EV_WHEEL && e.value == -2, "wheel -2 (%d)", e.value);
    CHECK(next_ev(&e) && e.type == HID_EV_BTN_UP && e.code == 2, "right up");
    CHECK(!next_ev(&e), "report ID 3 ignored");

    /* the keyboard on the same receiver still works */
    /* 同一接收器上的键盘仍然可用 */
    const uint8_t k1[8] = { 0, 0, HID_KEY_SPACE };
    queue_report(1, k1, 8); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_KEY_DOWN && e.code == HID_KEY_SPACE, "space on the receiver keyboard");
    hid_detach();
}

static void test_mouse_fallbacks(void)
{
    hid_event_t e;
    printf("hid mouse fallbacks\n");
    /* boot mouse whose report descriptor request STALLs: boot layout */
    /* 请求报告描述符时返回 STALL 的 boot 鼠标：使用 boot 布局 */
    fake_reset();
    dev_desc(F.dev, 0, 8, 0x1BCF, 0x0005);
    cfg_begin(); cfg_iface(0, 0, 3, 1, 2, sizeof k_rd_boot_mouse, 1, 4, 10); cfg_end();
    F.stall_rdesc = 1; F.stall_idle = 1;                        /* SET_IDLE unsupported: fine / 不支持 SET_IDLE：没关系 */
    hid_attach(g_now); run_ms(100);
    CHECK(hid_state() == HID_ST_READY && hid_has_mouse(), "boot mouse fallback: state %d '%s'", hid_state(), hid_error());
    CHECK(F.protocol[0] == 1, "switched to boot protocol");
    uint8_t b1[4] = { 0x04, 0, 0, 0 }, b0[4] = { 0 };
    queue_report(1, b1, 3); queue_report(1, b0, 3); run_ms(40);
    CHECK(next_ev(&e) && e.type == HID_EV_BTN_DOWN && e.code == 3, "middle down (boot layout)");
    CHECK(next_ev(&e) && e.type == HID_EV_BTN_UP && e.code == 3, "middle up");
    hid_detach();

    /* plain wheel mouse, not boot subclass: report protocol not requested */
    /* 普通滚轮鼠标，不是 boot 子类：不请求 report 协议 */
    fake_reset();
    dev_desc(F.dev, 0, 8, 0x093A, 0x2510);
    cfg_begin(); cfg_iface(0, 0, 3, 0, 0, sizeof k_rd_wheel_mouse, 1, 4, 10); cfg_end();
    F.rdesc[0] = k_rd_wheel_mouse; F.rdesc_len[0] = sizeof k_rd_wheel_mouse;
    hid_attach(g_now); run_ms(100);
    CHECK(hid_state() == HID_ST_READY && hid_has_mouse(), "wheel mouse ready");
    CHECK(F.protocol[0] == 0, "no SET_PROTOCOL for a non-boot interface");
    uint8_t w[4] = { 0, 0, 0, 0xFF };
    queue_report(1, w, 4); run_ms(20);
    CHECK(next_ev(&e) && e.type == HID_EV_WHEEL && e.value == -1, "wheel -1");
    hid_detach();
}

static void test_failures(void)
{
    printf("hid failures\n");
    /* a hub */
    /* 一个集线器（hub） */
    fake_reset();
    dev_desc(F.dev, 9, 64, 0x05E3, 0x0608);
    cfg_begin(); cfg_iface(0, 0, 9, 0, 0, 0, 1, 1, 12); cfg_end();
    hid_attach(g_now); run_ms(100);
    CHECK(hid_state() == HID_ST_FAILED && strstr(hid_error(), "hub"), "hub refused: '%s'", hid_error());

    /* a USB flash drive */
    /* 一个 U盘 */
    fake_reset();
    dev_desc(F.dev, 0, 64, 0x0781, 0x5567);
    cfg_begin(); cfg_iface(0, 0, 8, 6, 0x50, 0, 1, 64, 0); cfg_end();
    hid_attach(g_now); run_ms(100);
    CHECK(hid_state() == HID_ST_FAILED && strstr(hid_error(), "keyboard"), "flash drive: '%s'", hid_error());

    /* a device that never answers: 3 tries, then give up */
    /* 从不应答的设备：尝试 3 次后放弃 */
    fake_reset();
    F.dead = 1;
    hid_attach(g_now); run_ms(200);
    CHECK(hid_state() == HID_ST_FAILED && F.nlog == 3, "dead device: state %d after %d tries", hid_state(), F.nlog);

    /* keyboard that dies while running (interrupt errors) */
    /* 运行中失效的键盘（中断传输出错） */
    fake_reset();
    dev_desc(F.dev, 0, 8, 1, 2);
    cfg_begin(); cfg_iface(0, 0, 3, 1, 1, sizeof k_rd_kbd, 1, 8, 10); cfg_end();
    hid_attach(g_now); run_ms(100);
    CHECK(hid_state() == HID_ST_READY, "ready before the failure");
    F.dead = 1; run_ms(400);
    CHECK(hid_state() == HID_ST_FAILED, "gives up after repeated errors (state %d)", hid_state());
    hid_detach();
    CHECK(hid_state() == HID_ST_NONE, "detach clears the failure");
}

void test_hid(int *pass, int *fail)
{
    s_pass = pass;
    s_fail = fail;
    test_parsers();
    test_keyboard();
    test_receiver();
    test_mouse_fallbacks();
    test_failures();
}
