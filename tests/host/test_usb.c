/*
 * test_usb.c -- PC tests for the USB drive feature:
 *   drv/usb_std.c  descriptors and control requests (what EP0 answers)
 *   drv/usb_msc.c  Bulk-Only Transport + SCSI (what the computer's
 *                  mass-storage driver sees), on a RAM disk
 * test_usb.c —— "U盘"功能的 PC 端测试：
 *   drv/usb_std.c：描述符与控制请求（EP0 如何应答）
 *   drv/usb_msc.c：Bulk-Only Transport + SCSI（电脑的大容量存储驱动看到的内容），
 *                  运行在 RAM 盘上
 *
 * The STM32 register driver (drv/usb_otg.c) is replaced by a fake that
 * behaves like a computer's USB stack: it sends a 31-byte CBW, sends or
 * receives the data, clears a STALLed endpoint the way the BOT spec asks,
 * then reads the 13-byte CSW. sd_*() is a RAM disk with switches for
 * "card removed" and "read/write error".
 * STM32 寄存器驱动（drv/usb_otg.c）被替换为一个模拟实现，其行为与电脑的 USB 协议栈
 * 相同：发送 31 字节的 CBW，发送或接收数据，按 BOT 规范要求清除被 STALL 的端点，
 * 然后读取 13 字节的 CSW。sd_*() 是一个 RAM 盘，带有"卡已拔出"和"读/写错误"开关。
 *
 * Not covered here (needs the board): the OTG_FS registers, FIFOs,
 * interrupts and real enumeration by Windows / macOS / Linux.
 * 这里不覆盖的内容（需要实际板子）：OTG_FS 寄存器、FIFO、中断，以及 Windows /
 * macOS / Linux 的真实枚举过程。
 *
 * HINT: to reproduce a problem seen on a real computer, capture the traffic
 *       (Linux: usbmon / Wireshark, Windows: USBPcap), take the CBW bytes of
 *       the failing command and replay them here with cmd(): the CDB is
 *       CBW bytes 15.., H = bytes 8..11, direction = bit 7 of byte 12.
 * 提示：要复现在真实电脑上遇到的问题，先抓取通信数据（Linux：usbmon / Wireshark，
 *       Windows：USBPcap），取出失败命令的 CBW 字节，在这里用 cmd() 重放：CDB 是
 *       CBW 第 15 字节起的内容，H = 第 8..11 字节，方向 = 第 12 字节的 bit 7。
 * Background: docs/usb_drive.md sections 7-8 (BOT, the 13 cases, sense codes).
 * 背景资料：docs/usb_drive.md 第 7-8 节（BOT、13 种情况、sense 码）。
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "usb_std.h"
#include "usb_msc.h"
#include "sdcard.h"

static int *s_pass, *s_fail;
#define CHECK(cond, ...) do { if (cond) (*s_pass)++; else { (*s_fail)++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ------------------------------------------------------------ RAM disk (sd_*) */
/* Replaces drv/sdcard.c. g_present = card in the slot, g_ready = initialised,
 * g_fail_* = make the next read / write fail, g_inits / g_syncs = counters.
 * 替代 drv/sdcard.c。g_present = 卡在卡槽中，g_ready = 已初始化，
 * g_fail_* = 让下一次读 / 写失败，g_inits / g_syncs = 计数器。 */
#define DISK_SECTORS 300u
static uint8_t  g_disk[DISK_SECTORS * 512u];
static int      g_present = 1, g_ready = 1, g_fail_read, g_fail_write, g_inits, g_syncs;

int      sd_init(void)            { g_inits++; g_ready = g_present; return g_present ? 0 : -1; }
int      sd_present(void)         { if (!g_present) g_ready = 0; return g_present; }   /* sticky, like sdcard.c / 粘滞状态，与 sdcard.c 一致 */
int      sd_is_ready(void)        { if (!g_present) g_ready = 0; return g_ready; }
uint32_t sd_sector_count(void)    { return DISK_SECTORS; }
int      sd_sync(void)            { g_syncs++; return 0; }
int sd_read(uint8_t *buf, uint32_t sector, uint32_t count)
{
    if (!g_ready || g_fail_read || sector + count > DISK_SECTORS) return -2;
    memcpy(buf, g_disk + sector * 512u, count * 512u);
    return 0;
}
int sd_write(const uint8_t *buf, uint32_t sector, uint32_t count)
{
    if (!g_ready || g_fail_write || sector + count > DISK_SECTORS) return -2;
    memcpy(g_disk + sector * 512u, buf, count * 512u);
    return 0;
}

/* ------------------------------------------------------------ fake bulk endpoints */
/* Replaces the usbd_*() calls of drv/usb_otg.c. Instead of moving packets,
 * it records what usb_msc.c asked for; the "computer" code below (host_out,
 * host_clear, cmd) plays the other side. stalls_* count STALLs so a test can
 * check that the device stalled exactly when BOT 6.7 says it must.
 * 替代 drv/usb_otg.c 中的 usbd_*() 调用。它不真正搬运数据包，而是记录 usb_msc.c
 * 的请求；下面的"电脑"端代码（host_out、host_clear、cmd）扮演另一方。stalls_* 统计
 * STALL 次数，以便测试检查设备是否恰好在 BOT 6.7 要求的时候 STALL。 */
static struct {
    uint8_t       *out_buf;
    uint32_t       out_cap, out_got;
    int            out_armed, out_done;
    const uint8_t *in_buf;
    uint32_t       in_len;
    int            in_pending, in_done;
    int            halt_in, halt_out;
    int            stalls_in, stalls_out, aborts;
} F;

void usbd_out_start(uint8_t *buf, uint32_t len) { F.out_buf = buf; F.out_cap = len; F.out_armed = 1; F.out_done = 0; }
int  usbd_out_done(uint32_t *got) { if (!F.out_done) return 0; F.out_done = 0; *got = F.out_got; return 1; }
void usbd_in_start(const uint8_t *buf, uint32_t len) { F.in_buf = buf; F.in_len = len; F.in_pending = 1; F.in_done = 0; }
int  usbd_in_done(void) { if (!F.in_done) return 0; F.in_done = 0; return 1; }
void usbd_stall(uint8_t ep) { if (ep & 0x80u) { F.halt_in = 1; F.stalls_in++; } else { F.halt_out = 1; F.stalls_out++; } }
int  usbd_halted(uint8_t ep) { return ep & 0x80u ? F.halt_in : F.halt_out; }
void usbd_abort(void) { F.in_pending = 0; F.in_done = 0; F.out_done = 0; F.aborts++; }

/* computer -> device packet(s): delivered as one transfer (n may exceed the
 * armed size: the fake keeps only what fits but reports n, like the driver)
 * 电脑 -> 设备的数据包：作为一次传输交付（n 可以超过预备的大小：模拟实现只保留
 * 放得下的部分，但像驱动一样报告 n） */
static void host_out(const uint8_t *d, uint32_t n)
{
    uint32_t k = n < F.out_cap ? n : F.out_cap;
    memcpy(F.out_buf, d, k);
    F.out_got = n;
    F.out_armed = 0;
    F.out_done = 1;
}

/* the computer clears a halt (CLEAR_FEATURE ENDPOINT_HALT); the device may refuse
 * 电脑清除停止状态（CLEAR_FEATURE ENDPOINT_HALT）；设备可以拒绝 */
static void host_clear(uint8_t ep)
{
    if (!msc_on_clear_halt(ep)) return;
    if (ep & 0x80u) F.halt_in = 0; else F.halt_out = 0;
}

static void pump(int n) { for (int i = 0; i < n; i++) msc_poll(); }

/* ------------------------------------------------------------ one SCSI command */
typedef struct {
    int      csw;           /* 1 = a valid CSW arrived / 1 = 收到有效的 CSW */
    uint8_t  status;
    uint32_t residue, tag;
    uint8_t  data[8192];    /* IN data received / 收到的 IN 数据 */
    uint32_t got;
    int      stalls_in, stalls_out;
} xfer_t;
static xfer_t X;

static uint32_t rd_le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Send one command like a computer's mass-storage driver would:
 *   1. wait until the device has armed EP1 OUT for a CBW, send the CBW
 *   2. loop: run msc_poll(); clear any STALL at once (as a real host does);
 *      collect IN data; feed OUT data (write) in the chunk sizes asked for
 *   3. stop at the 13-byte CSW and decode it into X
 * cdb / cdb_len = SCSI command, hlen = H (bytes the host expects to move),
 * dir_in = 1 for device -> host, out = data for a write.
 * 像电脑的大容量存储驱动那样发送一条命令：
 *   1. 等待设备为 CBW 预备好 EP1 OUT，然后发送 CBW
 *   2. 循环：运行 msc_poll()；立即清除任何 STALL（与真实主机一样）；
 *      收集 IN 数据；按设备要求的块大小送入 OUT 数据（写操作）
 *   3. 收到 13 字节的 CSW 时停止，并把它解析到 X 中
 * cdb / cdb_len = SCSI 命令，hlen = H（主机预期传输的字节数），
 * dir_in = 1 表示设备 -> 主机，out = 写操作的数据。 */
static void cmd(const uint8_t *cdb, uint8_t cdb_len, uint32_t hlen, int dir_in, const uint8_t *out)
{
    static uint32_t tag = 0x1000;
    uint8_t cbw[31] = { 'U', 'S', 'B', 'C' };
    memset(&X, 0, sizeof X);
    tag++;
    cbw[4] = (uint8_t)tag; cbw[5] = (uint8_t)(tag >> 8);
    cbw[8] = (uint8_t)hlen; cbw[9] = (uint8_t)(hlen >> 8); cbw[10] = (uint8_t)(hlen >> 16); cbw[11] = (uint8_t)(hlen >> 24);
    cbw[12] = dir_in ? 0x80 : 0x00;
    cbw[14] = cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);
    int si = F.stalls_in, so = F.stalls_out;

    for (int i = 0; i < 50 && !F.out_armed; i++) msc_poll();      /* wait for "ready for CBW" / 等待"可以接收 CBW" */
    if (!F.out_armed) { printf("  (device not ready for a CBW)\n"); return; }
    host_out(cbw, sizeof cbw);

    uint32_t sent = 0;
    for (int it = 0; it < 20000 && !X.csw; it++) {
        msc_poll();
        /* a real host clears a stalled endpoint as soon as it sees the STALL
         * 真实主机一看到 STALL 就会清除该端点的停止状态 */
        if (F.halt_in) host_clear(0x81);
        if (F.halt_out) host_clear(0x01);
        if (F.in_pending) {                                          /* an IN transfer / 一次 IN 传输 */
            F.in_pending = 0;
            F.in_done = 1;
            if (F.in_len == 13u && rd_le32(F.in_buf) == 0x53425355u) {
                X.csw = 1;
                X.tag = rd_le32(F.in_buf + 4);
                X.residue = rd_le32(F.in_buf + 8);
                X.status = F.in_buf[12];
                msc_poll();                                          /* device sees the CSW went out / 让设备看到 CSW 已发出 */
                break;                                               /* next CBW belongs to the next command / 下一个 CBW 属于下一条命令 */
            } else if (X.got + F.in_len <= sizeof X.data) {
                memcpy(X.data + X.got, F.in_buf, F.in_len);
                X.got += F.in_len;
            }
        }
        if (!dir_in && F.out_armed && out && sent < hlen && !F.halt_out) {
            uint32_t n = hlen - sent < F.out_cap ? hlen - sent : F.out_cap;
            host_out(out + sent, n);
            sent += n;
        }
    }
    X.stalls_in = F.stalls_in - si;
    X.stalls_out = F.stalls_out - so;
    if (X.csw && X.tag != tag) printf("  (CSW tag %08x, expected %08x)\n", (unsigned)X.tag, (unsigned)tag);
}

static void request_sense(uint8_t *key, uint8_t *asc, uint8_t *ascq)
{
    uint8_t cdb[6] = { 0x03, 0, 0, 0, 18, 0 };
    cmd(cdb, 6, 18, 1, 0);
    *key = X.data[2] & 0x0Fu; *asc = X.data[12]; *ascq = X.data[13];
}

static void rw(int write, uint32_t lba, uint16_t n, uint32_t hlen, const uint8_t *out)
{
    uint8_t cdb[10] = { (uint8_t)(write ? 0x2A : 0x28), 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
                        0, (uint8_t)(n >> 8), (uint8_t)n, 0 };
    cmd(cdb, 10, hlen, !write, out);
}

/* ------------------------------------------------------------ usb_std tests */
/* Build an 8-byte SETUP packet and ask usb_std_setup() what to do.
 * rt = bmRequestType (0x80 = standard, device, IN; 0x02 = standard, endpoint,
 * OUT; 0xA1 / 0x21 = class, interface, IN / OUT), req = bRequest,
 * val = wValue, idx = wIndex, len = wLength.
 * 构造一个 8 字节的 SETUP 包，并询问 usb_std_setup() 该怎么做。
 * rt = bmRequestType（0x80 = 标准、设备、IN；0x02 = 标准、端点、OUT；
 * 0xA1 / 0x21 = 类、接口、IN / OUT），req = bRequest，
 * val = wValue，idx = wIndex，len = wLength。 */
static void setup(usb_ctrl_t *c, const usb_std_state_t *st, uint8_t rt, uint8_t req, uint16_t val, uint16_t idx, uint16_t len)
{
    uint8_t p[8] = { rt, req, (uint8_t)val, (uint8_t)(val >> 8), (uint8_t)idx, (uint8_t)(idx >> 8), (uint8_t)len, (uint8_t)(len >> 8) };
    usb_std_setup(p, st, c);
}

static void test_usb_std(void)
{
    usb_ctrl_t c;
    usb_std_state_t st = { 0, 0, 0 };
    printf("usb control requests\n");
    usb_std_init("0123456789ABCDEF01234567");

    setup(&c, &st, 0x80, 6, 0x0100, 0, 64);                     /* GET_DESCRIPTOR device / GET_DESCRIPTOR 设备描述符 */
    CHECK(c.kind == USBC_DATA_IN && c.len == 18 && c.data[0] == 18 && c.data[1] == 1, "device descriptor %d/%u", c.kind, c.len);
    CHECK(c.data[7] == 64 && (c.data[8] | c.data[9] << 8) == USB_VID && (c.data[10] | c.data[11] << 8) == USB_PID, "EP0 size / VID / PID");
    setup(&c, &st, 0x80, 6, 0x0100, 0, 8);                      /* first request of Windows: 8 bytes / Windows 的第一个请求：8 字节 */
    CHECK(c.kind == USBC_DATA_IN && c.len == 8, "clipped to wLength: %u", c.len);

    setup(&c, &st, 0x80, 6, 0x0200, 0, 9);
    CHECK(c.len == 9 && (c.data[2] | c.data[3] << 8) == 32, "config header, total %u", c.data[2] | c.data[3] << 8);
    setup(&c, &st, 0x80, 6, 0x0200, 0, 255);
    CHECK(c.len == 32 && c.data[9 + 5] == 0x08 && c.data[9 + 6] == 0x06 && c.data[9 + 7] == 0x50, "MSC / SCSI / BOT interface");
    CHECK(c.data[18 + 2] == 0x81 && c.data[18 + 3] == 2 && c.data[25 + 2] == 0x01 && c.data[25 + 3] == 2, "bulk EP 0x81 + 0x01");

    setup(&c, &st, 0x80, 6, 0x0300, 0, 255);
    CHECK(c.len == 4 && c.data[2] == 0x09 && c.data[3] == 0x04, "language ID 0x0409");
    setup(&c, &st, 0x80, 6, 0x0303, 0x0409, 255);
    CHECK(c.len == 2 + 2 * 24 && c.data[2] == '0' && c.data[3] == 0 && c.data[2 + 2 * 23] == '7', "serial string UTF-16, len %u", c.len);
    setup(&c, &st, 0x80, 6, 0x0302, 0x0409, 255);
    CHECK(c.kind == USBC_DATA_IN && c.data[2] == 'A', "product string");
    setup(&c, &st, 0x80, 6, 0x03EE, 0, 255);
    CHECK(c.kind == USBC_STALL, "MS OS string 0xEE: stall");
    setup(&c, &st, 0x80, 6, 0x0600, 0, 10);
    CHECK(c.kind == USBC_STALL, "device qualifier: stall (full speed only)");

    setup(&c, &st, 0x00, 5, 23, 0, 0);
    CHECK(c.kind == USBC_STATUS && c.action == USBA_SET_ADDRESS && c.arg == 23, "SET_ADDRESS 23");
    setup(&c, &st, 0x00, 5, 200, 0, 0);
    CHECK(c.kind == USBC_STALL, "SET_ADDRESS 200: stall");
    setup(&c, &st, 0x00, 9, 1, 0, 0);
    CHECK(c.kind == USBC_STATUS && c.action == USBA_SET_CONFIG && c.arg == 1, "SET_CONFIGURATION 1");
    setup(&c, &st, 0x00, 9, 2, 0, 0);
    CHECK(c.kind == USBC_STALL, "SET_CONFIGURATION 2: stall");

    setup(&c, &st, 0xA1, 0xFE, 0, 0, 1);
    CHECK(c.kind == USBC_STALL, "GET_MAX_LUN before configuration: stall");
    setup(&c, &st, 0x02, 1, 0, 0x81, 0);
    CHECK(c.kind == USBC_STALL, "CLEAR_FEATURE EP1 before configuration: stall");

    st.config = 1;
    setup(&c, &st, 0x80, 8, 0, 0, 1);
    CHECK(c.kind == USBC_DATA_IN && c.len == 1 && c.data[0] == 1, "GET_CONFIGURATION = 1");
    setup(&c, &st, 0x80, 0, 0, 0, 2);
    CHECK(c.kind == USBC_DATA_IN && c.len == 2 && c.data[0] == 1, "GET_STATUS device: self-powered");
    st.halt_in = 1;
    setup(&c, &st, 0x82, 0, 0, 0x81, 2);
    CHECK(c.kind == USBC_DATA_IN && c.data[0] == 1, "GET_STATUS EP1 IN: halted");
    setup(&c, &st, 0x82, 0, 0, 0x01, 2);
    CHECK(c.kind == USBC_DATA_IN && c.data[0] == 0, "GET_STATUS EP1 OUT: not halted");
    setup(&c, &st, 0x02, 1, 0, 0x81, 0);
    CHECK(c.kind == USBC_STATUS && c.action == USBA_CLEAR_HALT && c.arg == 0x81, "CLEAR_FEATURE halt EP 0x81");
    setup(&c, &st, 0x02, 3, 0, 0x01, 0);
    CHECK(c.kind == USBC_STATUS && c.action == USBA_SET_HALT && c.arg == 0x01, "SET_FEATURE halt EP 0x01");
    setup(&c, &st, 0x02, 1, 0, 0x83, 0);
    CHECK(c.kind == USBC_STALL, "CLEAR_FEATURE on a missing endpoint: stall");

    setup(&c, &st, 0xA1, 0xFE, 0, 0, 1);
    CHECK(c.kind == USBC_DATA_IN && c.len == 1 && c.data[0] == 0, "GET_MAX_LUN = 0");
    setup(&c, &st, 0x21, 0xFF, 0, 0, 0);
    CHECK(c.kind == USBC_STATUS && c.action == USBA_MSC_RESET, "Bulk-Only Mass Storage Reset");
    setup(&c, &st, 0x21, 0xFF, 0, 0, 4);
    CHECK(c.kind == USBC_STALL, "class request with OUT data: stall");
    setup(&c, &st, 0xC0, 0x01, 0, 0, 16);
    CHECK(c.kind == USBC_STALL, "vendor request: stall");
    setup(&c, &st, 0x81, 0x0A, 0, 0, 1);
    CHECK(c.kind == USBC_DATA_IN && c.data[0] == 0, "GET_INTERFACE = 0");
}

/* ------------------------------------------------------------ usb_msc tests */
static void test_usb_msc(void)
{
    uint8_t key, asc, ascq;
    static uint8_t pat[10 * 512], back[10 * 512];
    printf("usb mass storage (BOT + SCSI)\n");

    for (uint32_t i = 0; i < sizeof g_disk; i++) g_disk[i] = (uint8_t)(i * 7u + 3u);
    memset(&F, 0, sizeof F);
    msc_reset();
    msc_set_medium(0);

    /* card not lent yet: "no medium"
     * 卡尚未借出：报告"无介质" */
    uint8_t tur[6] = { 0 };
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.csw && X.status == 1, "TUR without medium fails: csw %d status %u", X.csw, X.status);
    request_sense(&key, &asc, &ascq);
    CHECK(X.got == 18 && key == 2 && asc == 0x3A, "sense NOT READY / medium not present: %x/%02x", key, asc);

    /* lend the card: first access reports "medium may have changed" once
     * 借出卡：首次访问时报告一次"介质可能已更换" */
    msc_set_medium(1);
    cmd(tur, 6, 0, 0, 0);
    request_sense(&key, &asc, &ascq);
    CHECK(key == 6 && asc == 0x28, "unit attention after the card appears: %x/%02x", key, asc);
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.csw && X.status == 0 && X.residue == 0, "TUR ok: status %u", X.status);

    uint8_t inq[6] = { 0x12, 0, 0, 0, 36, 0 };
    cmd(inq, 6, 36, 1, 0);
    CHECK(X.got == 36 && X.data[0] == 0 && X.data[1] == 0x80 && !memcmp(X.data + 8, "AudioBud", 8) && X.status == 0,
          "INQUIRY: removable direct-access, got %u", X.got);

    uint8_t cap[10] = { 0x25 };
    cmd(cap, 10, 8, 1, 0);
    CHECK(X.got == 8 && X.data[3] == (uint8_t)(DISK_SECTORS - 1u) && X.data[6] == 2 && X.data[7] == 0, "READ CAPACITY: last LBA %u",
          (unsigned)(X.data[2] << 8 | X.data[3]));

    uint8_t rfc[10] = { 0x23, 0, 0, 0, 0, 0, 0, 0, 252, 0 };
    cmd(rfc, 10, 252, 1, 0);
    CHECK(X.got == 12 && X.data[8] == 2 && X.status == 0 && X.residue == 240 && X.stalls_in == 1,
          "READ FORMAT CAPACITIES: 12 of 252 bytes, residue %u, stalls %d", (unsigned)X.residue, X.stalls_in);

    uint8_t ms6[6] = { 0x1A, 0, 0x3F, 0, 192, 0 };
    cmd(ms6, 6, 192, 1, 0);
    CHECK(X.got == 4 && X.data[0] == 3 && (X.data[2] & 0x80) == 0 && X.status == 0, "MODE SENSE(6): not write-protected");

    /* write 10 sectors (3 chunks of up to 4) then read them back
     * 写入 10 个扇区（分 3 块，每块最多 4 个），然后读回 */
    for (uint32_t i = 0; i < sizeof pat; i++) pat[i] = (uint8_t)(i ^ (i >> 9) ^ 0x5Au);
    rw(1, 40, 10, sizeof pat, pat);
    CHECK(X.csw && X.status == 0 && X.residue == 0, "WRITE(10) 10 sectors: status %u residue %u", X.status, (unsigned)X.residue);
    CHECK(!memcmp(g_disk + 40 * 512, pat, sizeof pat), "sectors 40..49 hold the written data");
    CHECK(g_disk[39 * 512 + 511] == (uint8_t)((39u * 512u + 511u) * 7u + 3u) && g_disk[50 * 512] == (uint8_t)(50u * 512u * 7u + 3u),
          "neighbour sectors untouched");
    rw(0, 40, 10, sizeof back, 0);
    memcpy(back, X.data, sizeof back);
    CHECK(X.got == sizeof pat && !memcmp(back, pat, sizeof pat) && X.status == 0, "READ(10) gives the same bytes back (%u)", (unsigned)X.got);
    CHECK(msc_kib_written() == 5 && msc_kib_read() >= 5, "statistics: wrote %u KiB, read %u KiB",
          (unsigned)msc_kib_written(), (unsigned)msc_kib_read());

    /* last sector ok, one past the end -> LBA out of range, IN stalled
     * 最后一个扇区正常；越过末尾一个 -> LBA 超出范围，IN 被 STALL */
    rw(0, DISK_SECTORS - 1u, 1, 512, 0);
    CHECK(X.status == 0 && X.got == 512, "read the last sector");
    rw(0, DISK_SECTORS - 1u, 2, 1024, 0);
    CHECK(X.status == 1 && X.got == 0 && X.residue == 1024 && X.stalls_in == 1, "read past the end: status %u residue %u",
          X.status, (unsigned)X.residue);
    request_sense(&key, &asc, &ascq);
    CHECK(key == 5 && asc == 0x21, "sense LBA out of range: %x/%02x", key, asc);

    /* case 5 (Hi > Di): computer asks for 8 sectors' worth, command reads 4
     * 情况 5（Hi > Di）：电脑要求 8 个扇区的数据量，命令只读 4 个 */
    rw(0, 0, 4, 4096, 0);
    CHECK(X.status == 0 && X.got == 2048 && X.residue == 2048 && X.stalls_in == 1, "Hi > Di: data %u residue %u stall %d",
          (unsigned)X.got, (unsigned)X.residue, X.stalls_in);
    /* case 7 (Hi < Di) and case 10 (wrong direction): phase error
     * 情况 7（Hi < Di）和情况 10（方向错误）：phase error（阶段错误） */
    rw(0, 0, 4, 1024, 0);
    CHECK(X.status == 2, "Hi < Di: phase error, status %u", X.status);
    uint8_t rd10[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
    cmd(rd10, 10, 512, 0, pat);
    CHECK(X.status == 2 && X.stalls_out == 1, "READ with an OUT data phase: phase error, OUT stalled");
    /* case 11 (Ho > Do): extra OUT data refused with a stall
     * 情况 11（Ho > Do）：多余的 OUT 数据以 STALL 拒绝 */
    rw(1, 60, 1, 1024, pat);
    CHECK(X.status == 0 && X.residue == 512 && X.stalls_out == 1 && !memcmp(g_disk + 60 * 512, pat, 512), "Ho > Do: residue %u",
          (unsigned)X.residue);

    /* SD failures
     * SD 卡故障 */
    g_fail_read = 1;
    rw(0, 8, 8, 4096, 0);
    g_fail_read = 0;
    CHECK(X.status == 1 && X.got == 0 && X.residue == 4096, "SD read error: status %u", X.status);
    request_sense(&key, &asc, &ascq);
    CHECK(key == 3 && asc == 0x11, "sense unrecovered read error: %x/%02x", key, asc);
    g_fail_write = 1;
    rw(1, 8, 2, 1024, pat);
    g_fail_write = 0;
    CHECK(X.status == 1, "SD write error: status %u", X.status);
    request_sense(&key, &asc, &ascq);
    CHECK(key == 3 && asc == 0x0C, "sense write error: %x/%02x", key, asc);

    /* unknown command
     * 未知命令 */
    uint8_t bad[6] = { 0xE7 };
    cmd(bad, 6, 0, 0, 0);
    CHECK(X.status == 1, "unknown opcode fails");
    request_sense(&key, &asc, &ascq);
    CHECK(key == 5 && asc == 0x20, "sense invalid command: %x/%02x", key, asc);

    /* card pulled out while lent, then back: not ready, then unit attention
     * 借出期间卡被拔出后又插回：先报告未就绪，然后报告 unit attention */
    g_present = 0;
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.status == 1, "card removed: TUR fails");
    g_present = 1;
    int inits = g_inits;
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.status == 1 && g_inits == inits + 1, "card back: re-initialised, unit attention first");
    request_sense(&key, &asc, &ascq);
    CHECK(key == 6 && asc == 0x28, "sense medium changed: %x/%02x", key, asc);
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.status == 0, "then ready");

    /* invalid CBW: both endpoints stay stalled until the reset recovery
     * 无效的 CBW：两个端点都保持 STALL，直到复位恢复（reset recovery） */
    for (int i = 0; i < 50 && !F.out_armed; i++) msc_poll();
    uint8_t junk[20] = { 'X', 'Y' };
    host_out(junk, sizeof junk);
    pump(3);
    CHECK(F.halt_in && F.halt_out, "invalid CBW: IN and OUT stalled");
    host_clear(0x81); host_clear(0x01);
    CHECK(F.halt_in && F.halt_out, "clearing the halt is refused before the reset");
    msc_reset();                                                    /* class request from EP0 / 来自 EP0 的类请求 */
    host_clear(0x81); host_clear(0x01);
    CHECK(!F.halt_in && !F.halt_out, "after Bulk-Only reset the halts clear");
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.csw && X.status == 0, "commands work again after reset recovery");

    /* SYNCHRONIZE CACHE and eject
     * SYNCHRONIZE CACHE 与弹出 */
    uint8_t sync[10] = { 0x35 };
    int syncs = g_syncs;
    cmd(sync, 10, 0, 0, 0);
    CHECK(X.status == 0 && g_syncs == syncs + 1, "SYNCHRONIZE CACHE flushes the card");
    uint8_t ej[6] = { 0x1B, 0, 0, 0, 0x02, 0 };
    cmd(ej, 6, 0, 0, 0);
    CHECK(X.status == 0 && msc_ejected(), "eject: ok, msc_ejected() once the CSW is out");
    cmd(tur, 6, 0, 0, 0);
    CHECK(X.status == 1, "after eject: no medium");
    msc_set_medium(1);
    CHECK(!msc_ejected(), "lending the card again clears the eject");
}

void test_usb(int *pass, int *fail)
{
    s_pass = pass;
    s_fail = fail;
    test_usb_std();
    test_usb_msc();
}
