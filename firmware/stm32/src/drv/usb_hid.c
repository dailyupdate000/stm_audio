/* usb_hid.c -- see usb_hid.h
 *
 * USB keyboard / mouse support, host side: enumeration + report decoding.
 * Portable C; all bus traffic goes through the usbh_*() transfer layer
 * (drv/usb_host.c on the board, a fake in tests/host/test_hid.c).
 *
 * Enumeration, one control transfer per step (USB 2.0 9.1.2 and chapter 9
 * requests; HID 1.11 chapter 7):
 *
 *   step            request (bmRequestType bRequest wValue wIndex wLength)
 *   ------------    ---------------------------------------------------------
 *   S_DEV8          80 06 0100 0000 0008   first 8 bytes of the device
 *                                          descriptor, at address 0: gives
 *                                          bMaxPacketSize0 (byte 7)
 *   S_ADDR          00 05 0001 0000 0000   SET_ADDRESS 1, then 10 ms pause
 *                                          (2 ms SetAddress recovery, USB 2.0
 *                                          9.2.6.3 p. 274)
 *   S_DEV18         80 06 0100 0000 0012   whole device descriptor: VID, PID,
 *                                          class (a hub, class 9, is refused)
 *   S_CFG9          80 06 0200 0000 0009   configuration descriptor head:
 *                                          wTotalLength
 *   S_CFG           80 06 0200 0000 len    everything: interfaces, HID and
 *                                          endpoint descriptors -> pick <= 2
 *                                          HID interfaces (hid_parse_config)
 *   S_SETCFG        00 09 cfg  0000 0000   SET_CONFIGURATION: device active
 *   per interface:
 *     keyboard      21 0B 0000 if   0000   SET_PROTOCOL boot (HID 7.2.6)
 *                   21 0A 0000 if   0000   SET_IDLE 0: report only on change
 *     mouse         81 06 2200 if   len    GET_DESCRIPTOR report descriptor
 *                                          -> hid_parse_mouse() finds the
 *                                          buttons / X / Y / wheel
 *                   21 0B 0001 if   0000   SET_PROTOCOL report (boot mice)
 *                   21 0A 0000 if   0000   SET_IDLE 0
 *   S_RUN           interrupt IN on each interface's endpoint, every
 *                   bInterval ms: NAK = nothing new, data = a report
 *
 * A STALL on SET_PROTOCOL / SET_IDLE is not an error: many devices do not
 * implement them (they are optional for non-boot devices, HID 7.2 p. 61).
 *
 * Keyboard reports (boot protocol, HID 1.11 appendix B.1, p. 69):
 *   byte 0 modifier bits (Ctrl / Shift / Alt / GUI, left and right)
 *   byte 1 reserved
 *   bytes 2-7 up to 6 keys held down now (usage IDs, 0 = empty slot)
 * A key that appears in the list is a KEY_DOWN, one that disappears a KEY_UP
 * (we keep the previous report). Six times 0x01 ("ErrorRollOver") means too
 * many keys at once: that report is ignored. Keyboards repeat nothing by
 * themselves; the auto-repeat (500 ms, then every 80 ms) is made here.
 *
 * Mouse reports: positions of the fields come from the report descriptor
 * (hid_parse_mouse below). If that fails on a boot mouse, the fixed boot
 * layout is used instead: byte 0 buttons, byte 1 X, byte 2 Y, no wheel
 * (HID 1.11 appendix B.2, p. 71).
 *
 * Memory: 384 bytes of CCM (descriptor buffer 256 + 2 report buffers of
 * 64) and ~200 bytes of SRAM (state, event queue).
 *
 * HINT: the console command "usb" prints the state, VID:PID, the last
 *       error and a report counter. To see what a strange device sends,
 *       capture it on a PC (Wireshark + USBPcap / usbmon) and replay the
 *       report descriptor and reports in tests/host/test_hid.c.
 */
#include <string.h>
#include "platform.h"           /* AB_CCM */
#include "usb_hid.h"

/* ------------------------------------------------------------ constants */
#define CBUF_BYTES      256u    /* descriptor buffer: config + report descriptors */
#define REP_BYTES       64u     /* one interrupt packet (full-speed max) */
#define MAX_PIPES       2u      /* keyboard + mouse, e.g. a wireless set */
#define EVQ_LEN         16u     /* event queue (power of 2) */
#define DEV_ADDR        1u      /* the one device we talk to gets address 1 */
#define STEP_TRIES      3       /* a failed enumeration step is tried 3 times */
#define RUN_ERR_MAX     25      /* consecutive interrupt errors -> give up */
#define REPEAT_FIRST_MS 500u
#define REPEAT_NEXT_MS  80u

/* pipe kinds */
enum { K_NONE = 0, K_KEYBOARD, K_MOUSE };

/* enumeration steps */
enum {
    S_IDLE = 0, S_DEV8, S_ADDR, S_DEV18, S_CFG9, S_CFG, S_SETCFG,
    S_IF_PROTO, S_IF_IDLE, S_IF_RDESC, S_IF_PROTO_RPT, S_RUN, S_FAIL,
};

typedef struct {
    hid_iface_t     ifc;
    uint8_t         kind;           /* K_xxx */
    uint8_t         busy;           /* an interrupt IN is in flight */
    uint8_t         errs;           /* consecutive errors */
    uint32_t        next_ms;        /* when to ask again */
    hid_mouse_map_t map;            /* K_MOUSE: where the fields are */
    uint8_t         prev[8];        /* keyboard: last report; mouse: [0] = buttons */
} pipe_t;

/* Buffers: no initial value needed, only the CPU touches them (the host
 * driver copies FIFO words), so they live in CCM RAM and leave the scarce
 * DMA-capable SRAM alone (docs/architecture.md section 6). */
static AB_CCM uint8_t s_cbuf[CBUF_BYTES] __attribute__((aligned(4)));
static AB_CCM uint8_t s_rep[MAX_PIPES][REP_BYTES] __attribute__((aligned(4)));

static struct {
    uint8_t     step, tries, ctrl_busy, cur;    /* cur = interface being set up */
    uint8_t     mps0, cfg_value, npipes;
    uint16_t    cfg_total;                      /* wTotalLength of the configuration */
    uint16_t    vid, pid;
    uint32_t    wait_until;                     /* pause before the next step */
    uint8_t     wait;                           /* wait_until is valid */
    pipe_t      pipe[MAX_PIPES];
    const char *err;
    uint32_t    reports;
    /* auto-repeat */
    uint8_t     rep_key, rep_mods;
    uint32_t    rep_next;
    /* event queue */
    hid_event_t q[EVQ_LEN];
    uint8_t     q_head, q_tail;
} s;

/* ------------------------------------------------------------ events */
static void push(uint8_t type, uint8_t code, uint8_t mods, int8_t value)
{
    uint8_t next = (uint8_t)((s.q_head + 1u) & (EVQ_LEN - 1u));
    if (next == s.q_tail) return;                   /* full: drop (the app reads every 2 ms) */
    s.q[s.q_head].type = type;
    s.q[s.q_head].code = code;
    s.q[s.q_head].mods = mods;
    s.q[s.q_head].value = value;
    s.q_head = next;
}

int hid_get_event(hid_event_t *ev)
{
    if (s.q_head == s.q_tail) return 0;
    *ev = s.q[s.q_tail];
    s.q_tail = (uint8_t)((s.q_tail + 1u) & (EVQ_LEN - 1u));
    return 1;
}

/* ------------------------------------------------------------ config descriptor */
/* Descriptor types (USB 2.0 table 9-5 p. 279, HID 1.11 7.1 p. 59). */
#define DT_CONFIG    2u
#define DT_INTERFACE 4u
#define DT_ENDPOINT  5u
#define DT_HID       0x21u
#define DT_REPORT    0x22u

/* A configuration descriptor is a chain of descriptors, each starting with
 * bLength, bDescriptorType (USB 2.0 9.6.3, p. 293):
 *   config 09 02 ..  interface 09 04 ..  HID 09 21 ..  endpoint 07 05 ..
 * Interface (table 9-12 p. 296): [2] bInterfaceNumber [3] bAlternateSetting
 *   [5] bInterfaceClass (3 = HID) [6] subclass (1 = boot) [7] protocol
 * HID (HID 1.11 6.2.1 p. 32): [5] bNumDescriptors, then 3 bytes each:
 *   bDescriptorType (0x22 = report) + wDescriptorLength
 * Endpoint (table 9-13 p. 297): [2] bEndpointAddress (bit 7 = IN)
 *   [3] bmAttributes (bits 1:0 = 3 interrupt) [4-5] wMaxPacketSize
 *   [6] bInterval (ms at low / full speed) */
int hid_parse_config(const uint8_t *d, uint16_t len, hid_iface_t *out, int max, uint8_t *cfg_value)
{
    int n = 0;
    hid_iface_t *cur = 0;                           /* HID interface being read, or none */
    *cfg_value = 0;
    for (uint32_t i = 0; i + 2u <= len; ) {
        uint8_t bl = d[i], ty = d[i + 1];
        if (bl < 2u || i + bl > len) break;         /* broken chain: stop */
        if (ty == DT_CONFIG && bl >= 9u) {
            *cfg_value = d[i + 5];
        } else if (ty == DT_INTERFACE && bl >= 9u) {
            cur = 0;
            /* alternate settings other than 0 are not selected (no SET_INTERFACE) */
            if (d[i + 3] == 0u && d[i + 5] == 3u && n < max) {
                cur = &out[n++];
                memset(cur, 0, sizeof *cur);
                cur->iface = d[i + 2];
                cur->subclass = d[i + 6];
                cur->protocol = d[i + 7];
            }
        } else if (ty == DT_HID && cur && bl >= 9u) {
            uint8_t nd = d[i + 5];
            for (uint8_t k = 0; k < nd && 6u + 3u * k + 2u < bl; k++) {
                if (d[i + 6 + 3 * k] == DT_REPORT) {
                    cur->rdesc_len = (uint16_t)(d[i + 7 + 3 * k] | (d[i + 8 + 3 * k] << 8));
                    break;
                }
            }
        } else if (ty == DT_ENDPOINT && cur && bl >= 7u && !cur->ep) {
            if ((d[i + 2] & 0x80u) && (d[i + 3] & 3u) == 3u) {     /* interrupt IN */
                uint16_t mps = (uint16_t)((d[i + 4] | (d[i + 5] << 8)) & 0x7FFu);
                cur->ep = d[i + 2] & 0x0Fu;
                cur->mps = (uint8_t)(mps > REP_BYTES ? REP_BYTES : mps);
                cur->interval = d[i + 6] ? d[i + 6] : 1u;
            }
        }
        i += bl;
    }
    /* keep only interfaces we can read (with an interrupt IN endpoint) */
    int k = 0;
    for (int j = 0; j < n; j++) if (out[j].ep && out[j].mps) out[k++] = out[j];
    return k;
}

/* ------------------------------------------------------------ report descriptor */
/* A report descriptor is a list of short items (HID 1.11 6.2.2.2, p. 36):
 *   prefix byte = bTag (7:4) | bType (3:2: 0 main, 1 global, 2 local) | bSize (1:0: 0/1/2/4 bytes)
 * followed by 0, 1, 2 or 4 data bytes, little endian. Long items (prefix
 * 0xFE) are skipped. Items used here:
 *   main   Input 0x80 (data bits: 0 constant, 1 variable, 2 relative),
 *          Collection 0xA0, End Collection 0xC0          (6.2.2.4, p. 38)
 *   global Usage Page 0x04, Logical Min 0x14, Report Size 0x74,
 *          Report ID 0x84, Report Count 0x94, Push 0xA4, Pop 0xB4 (6.2.2.7, p. 45)
 *   local  Usage 0x08, Usage Min 0x18, Usage Max 0x28    (6.2.2.8, p. 49)
 * Each Input item adds report_count fields of report_size bits to the
 * report of the current Report ID; field j gets usage j of the local usage
 * list (the last one repeats) or usage_min + j. Reports with different IDs
 * are counted separately, and their first byte is the ID itself. */
#define MAX_IDS    8
#define MAX_USAGES 8

typedef struct { uint16_t page; uint8_t size, count, id; } globals_t;

static void set_field(uint16_t *bit, uint8_t *size, uint8_t *id_of, uint16_t off, uint8_t sz, uint8_t id)
{
    if (*size) return;                              /* keep the first one found */
    *bit = off; *size = sz; *id_of = id;
}

int hid_parse_mouse(const uint8_t *d, uint16_t len, hid_mouse_map_t *m)
{
    globals_t g = { 0, 0, 0, 0 }, stack[2];
    int sp = 0;
    uint32_t usages[MAX_USAGES];
    int nu = 0, have_min = 0, have_max = 0, any_id = 0;
    uint32_t umin = 0, umax = 0;
    struct { uint8_t id; uint16_t bits; } pos[MAX_IDS];
    int npos = 1, cur = 0;                          /* pos[0] = report ID 0 */
    uint8_t x_id = 0, y_id = 0, w_id = 0, btn_id[5] = { 0 }, btn_sz[5] = { 0 };
    uint8_t y_sz = 0;

    memset(m, 0, sizeof *m);
    for (int b = 0; b < 5; b++) m->btn_bit[b] = 0xFFFFu;
    pos[0].id = 0; pos[0].bits = 0;

    for (uint32_t i = 0; i < len; ) {
        uint8_t pre = d[i];
        if (pre == 0xFEu) {                         /* long item: FE size tag data... */
            if (i + 1u >= len) break;
            i += 3u + d[i + 1];
            continue;
        }
        uint8_t sz = (uint8_t)(pre & 3u); if (sz == 3u) sz = 4u;
        if (i + 1u + sz > len) break;
        uint32_t v = 0;
        for (uint8_t k = 0; k < sz; k++) v |= (uint32_t)d[i + 1 + k] << (8u * k);
        uint8_t tag = (uint8_t)(pre & 0xFCu);       /* tag + type, size bits removed */
        i += 1u + sz;

        switch (tag) {
        /* ---- global ---- */
        case 0x04: g.page = (uint16_t)v; break;                         /* Usage Page */
        case 0x74: g.size = (uint8_t)(v > 32u ? 32u : v); break;        /* Report Size */
        case 0x94: g.count = (uint8_t)(v > 255u ? 255u : v); break;     /* Report Count */
        case 0x84: {                                                    /* Report ID */
            g.id = (uint8_t)v; any_id = 1;
            cur = -1;
            for (int k = 0; k < npos; k++) if (pos[k].id == g.id) cur = k;
            if (cur < 0) {
                if (npos >= MAX_IDS) return 0;      /* too many reports for this little parser */
                cur = npos++; pos[cur].id = g.id; pos[cur].bits = 0;
            }
            break;
        }
        case 0xA4: if (sp < 2) stack[sp++] = g; break;                  /* Push */
        case 0xB4: if (sp > 0) g = stack[--sp]; break;                  /* Pop */
        /* ---- local ---- */
        case 0x08:                                                      /* Usage */
            if (nu < MAX_USAGES) usages[nu++] = sz == 4u ? v : ((uint32_t)g.page << 16) | v;
            break;
        case 0x18: umin = sz == 4u ? v : ((uint32_t)g.page << 16) | v; have_min = 1; break;
        case 0x28: umax = sz == 4u ? v : ((uint32_t)g.page << 16) | v; have_max = 1; break;
        /* ---- main ---- */
        case 0x80: {                                                    /* Input */
            uint16_t base = pos[cur].bits;
            if (!(v & 1u) && (v & 2u)) {            /* data, variable: one usage per field */
                for (uint32_t j = 0; j < g.count; j++) {
                    uint32_t u;
                    if (nu) u = usages[j < (uint32_t)nu ? j : (uint32_t)nu - 1u];
                    else if (have_min && have_max && umin + j <= umax) u = umin + j;
                    else break;
                    uint16_t off = (uint16_t)(base + j * g.size);
                    uint16_t page = (uint16_t)(u >> 16), id = (uint16_t)(u & 0xFFFFu);
                    if (page == 0x09u && id >= 1u && id <= 5u && g.size == 1u) {           /* Button page */
                        if (!btn_sz[id - 1u]) { m->btn_bit[id - 1u] = off; btn_sz[id - 1u] = 1; btn_id[id - 1u] = g.id; }
                    } else if (page == 0x01u && (v & 4u)) {                                   /* Generic Desktop, relative */
                        if (id == 0x30u) set_field(&m->x_bit, &m->x_size, &x_id, off, g.size, g.id);
                        else if (id == 0x31u) set_field(&m->y_bit, &y_sz, &y_id, off, g.size, g.id);
                        else if (id == 0x38u) set_field(&m->w_bit, &m->w_size, &w_id, off, g.size, g.id);
                    }
                }
            }
            pos[cur].bits = (uint16_t)(base + (uint32_t)g.size * g.count);
            nu = 0; have_min = have_max = 0;
            break;
        }
        case 0x90: case 0xB0: case 0xA0: case 0xC0:                     /* Output, Feature, (End) Collection */
            nu = 0; have_min = have_max = 0;
            break;
        default: break;                             /* other items do not matter here */
        }
    }
    if (!m->x_size) return 0;                       /* no relative X: not a mouse */
    m->y_size = y_sz;
    m->report_id = any_id ? x_id : 0u;
    /* fields of another report than X's are not ours */
    if (y_id != x_id) m->y_size = 0;
    if (w_id != x_id) m->w_size = 0;
    for (int b = 0; b < 5; b++) if (btn_sz[b] && btn_id[b] != x_id) m->btn_bit[b] = 0xFFFFu;
    m->ok = 1;
    return 1;
}

void hid_boot_mouse_map(hid_mouse_map_t *m)
{
    memset(m, 0, sizeof *m);
    for (int b = 0; b < 5; b++) m->btn_bit[b] = 0xFFFFu;
    m->btn_bit[0] = 0; m->btn_bit[1] = 1; m->btn_bit[2] = 2;    /* byte 0 bits 0-2 */
    m->x_bit = 8;  m->x_size = 8;                               /* byte 1 */
    m->y_bit = 16; m->y_size = 8;                               /* byte 2 */
    m->ok = 1;
}

/* size bits starting at bit off (little endian, bit 0 = LSB of byte 0),
 * sign-extended; 0 if the field lies beyond the received bytes */
static int32_t field(const uint8_t *r, uint16_t len, uint16_t off, uint8_t size)
{
    if (!size || (uint32_t)off + size > (uint32_t)len * 8u) return 0;
    uint32_t v = 0;
    for (uint8_t k = 0; k < size; k++) {
        uint16_t b = (uint16_t)(off + k);
        if (r[b >> 3] & (1u << (b & 7u))) v |= 1u << k;
    }
    if (size < 32u && (v & (1u << (size - 1u)))) v |= ~0u << size;     /* negative */
    return (int32_t)v;
}

/* ------------------------------------------------------------ reports */
static int in_list(const uint8_t *keys, uint8_t k)
{
    for (int i = 0; i < 6; i++) if (keys[i] == k) return 1;
    return 0;
}

static void keyboard_report(pipe_t *p, const uint8_t *r, uint16_t len, uint32_t now)
{
    uint8_t cur[8] = { 0 };
    if (len < 3u) return;
    memcpy(cur, r, len > 8u ? 8u : len);
    for (int i = 2; i < 8; i++) if (cur[i] == 0x01u) return;   /* ErrorRollOver: phantom state */
    const uint8_t *was = p->prev + 2, *now_keys = cur + 2;
    for (int i = 0; i < 6; i++) {                               /* released */
        if (was[i] >= 4u && !in_list(now_keys, was[i])) {
            push(HID_EV_KEY_UP, was[i], cur[0], 0);
            if (s.rep_key == was[i]) s.rep_key = 0;
        }
    }
    for (int i = 0; i < 6; i++) {                               /* pressed */
        if (now_keys[i] >= 4u && !in_list(was, now_keys[i])) {
            push(HID_EV_KEY_DOWN, now_keys[i], cur[0], 0);
            s.rep_key = now_keys[i];                            /* the newest key repeats */
            s.rep_next = now + REPEAT_FIRST_MS;
        }
    }
    s.rep_mods = cur[0];
    memcpy(p->prev, cur, 8);
}

static void mouse_report(pipe_t *p, const uint8_t *r, uint16_t len)
{
    const hid_mouse_map_t *m = &p->map;
    if (m->report_id) {                             /* first byte = report ID */
        if (len < 1u || r[0] != m->report_id) return;
        r++; len--;
    }
    uint8_t btn = 0;
    for (int b = 0; b < 5; b++)
        if (m->btn_bit[b] != 0xFFFFu && field(r, len, m->btn_bit[b], 1) != 0) btn |= (uint8_t)(1u << b);
    uint8_t ch = (uint8_t)(btn ^ p->prev[0]);
    for (int b = 0; b < 5; b++)
        if (ch & (1u << b)) push((btn & (1u << b)) ? HID_EV_BTN_DOWN : HID_EV_BTN_UP, (uint8_t)(b + 1), 0, 0);
    p->prev[0] = btn;
    if (m->w_size) {
        int32_t w = field(r, len, m->w_bit, m->w_size);
        if (w > 127) w = 127;
        if (w < -127) w = -127;
        if (w) push(HID_EV_WHEEL, 0, 0, (int8_t)w);
    }
    /* X / Y movement is not used: the OLED has no pointer */
}

/* ------------------------------------------------------------ control steps */
static void ctrl(uint8_t bm, uint8_t req, uint16_t val, uint16_t idx, uint16_t len)
{
    uint8_t setup[8] = { bm, req, (uint8_t)val, (uint8_t)(val >> 8),
                         (uint8_t)idx, (uint8_t)(idx >> 8), (uint8_t)len, (uint8_t)(len >> 8) };
    uint8_t addr = s.step == S_DEV8 || s.step == S_ADDR ? 0u : DEV_ADDR;
    usbh_ctrl_start(addr, s.mps0, setup, s_cbuf);
    s.ctrl_busy = 1;
}

static void fail(const char *why)
{
    usbh_xfer_abort();
    s.step = S_FAIL;
    s.err = why;
    s.ctrl_busy = 0;
    s.npipes = 0;
}

static void go(uint8_t step) { s.step = step; s.tries = 0; }

/* Send the request of the current step. */
static void issue(void)
{
    pipe_t *p = &s.pipe[s.cur];
    switch (s.step) {
    case S_DEV8:   ctrl(0x80, 0x06, 0x0100, 0, 8); break;               /* GET_DESCRIPTOR device */
    case S_ADDR:   ctrl(0x00, 0x05, DEV_ADDR, 0, 0); break;             /* SET_ADDRESS */
    case S_DEV18:  ctrl(0x80, 0x06, 0x0100, 0, 18); break;
    case S_CFG9:   ctrl(0x80, 0x06, 0x0200, 0, 9); break;               /* GET_DESCRIPTOR config */
    case S_CFG:    ctrl(0x80, 0x06, 0x0200, 0, s.cfg_total > CBUF_BYTES ? CBUF_BYTES : s.cfg_total); break;
    case S_SETCFG: ctrl(0x00, 0x09, s.cfg_value, 0, 0); break;          /* SET_CONFIGURATION */
    case S_IF_PROTO:     ctrl(0x21, 0x0B, 0, p->ifc.iface, 0); break;   /* SET_PROTOCOL boot */
    case S_IF_PROTO_RPT: ctrl(0x21, 0x0B, 1, p->ifc.iface, 0); break;   /* SET_PROTOCOL report */
    case S_IF_IDLE:      ctrl(0x21, 0x0A, 0, p->ifc.iface, 0); break;   /* SET_IDLE 0 = indefinite */
    case S_IF_RDESC: {
        uint16_t l = p->ifc.rdesc_len ? p->ifc.rdesc_len : CBUF_BYTES;
        ctrl(0x81, 0x06, 0x2200, p->ifc.iface, l > CBUF_BYTES ? CBUF_BYTES : l);   /* report descriptor */
        break;
    }
    default: break;
    }
}

/* First step of interface s.cur, or S_RUN after the last one. */
static void start_iface(void)
{
    while (s.cur < s.npipes && s.pipe[s.cur].kind == K_NONE) s.cur++;
    if (s.cur >= s.npipes) {
        int any = 0;
        for (uint8_t i = 0; i < s.npipes; i++) {
            pipe_t *p = &s.pipe[i];
            if (p->kind == K_NONE) continue;
            usbh_intr_open(i, DEV_ADDR, p->ifc.ep, p->ifc.mps);
            p->busy = 0; p->errs = 0; p->next_ms = 0;
            memset(p->prev, 0, sizeof p->prev);
            any = 1;
        }
        if (!any) { fail("no keyboard or mouse"); return; }
        go(S_RUN);
        return;
    }
    go(s.pipe[s.cur].kind == K_KEYBOARD ? S_IF_PROTO : S_IF_RDESC);
}

/* Choose up to 2 interfaces: boot keyboard first, then a mouse (boot or
 * found by its report descriptor), e.g. interface 0 + 1 of a wireless set. */
static void choose(const hid_iface_t *f, int n)
{
    s.npipes = 0;
    for (int pass = 0; pass < 3 && s.npipes < MAX_PIPES; pass++) {
        for (int i = 0; i < n && s.npipes < MAX_PIPES; i++) {
            int kbd = f[i].subclass == 1u && f[i].protocol == 1u;
            int mouse = f[i].subclass == 1u && f[i].protocol == 2u;
            if ((pass == 0 && kbd) || (pass == 1 && mouse) || (pass == 2 && !kbd && !mouse)) {
                pipe_t *p = &s.pipe[s.npipes++];
                memset(p, 0, sizeof *p);
                p->ifc = f[i];
                p->kind = kbd ? K_KEYBOARD : K_MOUSE;   /* others: try as a mouse */
            }
        }
    }
}

/* One control transfer finished with result r (UH_OK / UH_STALL / UH_ERR). */
static void step_done(int r, uint16_t got, uint32_t now)
{
    pipe_t *p = &s.pipe[s.cur];
    int optional = s.step == S_IF_PROTO || s.step == S_IF_PROTO_RPT || s.step == S_IF_IDLE;
    if (r != UH_OK && !optional) {
        if (r == UH_ERR && ++s.tries < STEP_TRIES) { s.wait = 1; s.wait_until = now + 20u; return; }   /* again */
        if (s.step == S_IF_RDESC) {                 /* no report descriptor */
            if (p->ifc.protocol == 2u) { hid_boot_mouse_map(&p->map); go(S_IF_PROTO); }
            else { p->kind = K_NONE; s.cur++; start_iface(); }
            return;
        }
        fail(s.step <= S_DEV8 ? "device does not answer" : "device refused setup");
        return;
    }
    switch (s.step) {
    case S_DEV8:
        if (got < 8u) { fail("short device descriptor"); return; }
        s.mps0 = s_cbuf[7];                         /* bMaxPacketSize0: 8, 16, 32 or 64 */
        if (s.mps0 != 8u && s.mps0 != 16u && s.mps0 != 32u && s.mps0 != 64u) s.mps0 = 8u;
        go(S_ADDR);
        break;
    case S_ADDR:
        s.wait = 1; s.wait_until = now + 10u;       /* SetAddress recovery (2 ms) + margin */
        go(S_DEV18);
        break;
    case S_DEV18:
        if (got < 18u) { fail("short device descriptor"); return; }
        s.vid = (uint16_t)(s_cbuf[8] | (s_cbuf[9] << 8));
        s.pid = (uint16_t)(s_cbuf[10] | (s_cbuf[11] << 8));
        if (s_cbuf[4] == 9u) { fail("USB hubs are not supported"); return; }
        go(S_CFG9);
        break;
    case S_CFG9:
        if (got < 9u) { fail("short config descriptor"); return; }
        s.cfg_total = (uint16_t)(s_cbuf[2] | (s_cbuf[3] << 8));    /* wTotalLength */
        if (s.cfg_total < 9u) { fail("bad config descriptor"); return; }
        go(S_CFG);
        break;
    case S_CFG: {
        hid_iface_t f[4];
        int n = hid_parse_config(s_cbuf, got, f, 4, &s.cfg_value);
        if (n == 0) { fail("not a keyboard or mouse"); return; }
        choose(f, n);
        go(S_SETCFG);
        break;
    }
    case S_SETCFG:
        s.cur = 0;
        start_iface();
        break;
    case S_IF_RDESC:
        if (hid_parse_mouse(s_cbuf, got, &p->map)) {
            /* boot-subclass mice may still be in boot mode: ask for the
             * report protocol that this descriptor describes */
            go(p->ifc.subclass == 1u ? S_IF_PROTO_RPT : S_IF_IDLE);
        } else if (p->ifc.protocol == 2u) {         /* unreadable descriptor: boot layout */
            hid_boot_mouse_map(&p->map);
            go(S_IF_PROTO);
        } else {                                    /* e.g. a media-key interface */
            p->kind = K_NONE;
            s.cur++;
            start_iface();
        }
        break;
    case S_IF_PROTO:                                /* (STALL is fine here) */
    case S_IF_PROTO_RPT:
        go(S_IF_IDLE);
        break;
    case S_IF_IDLE:
        s.cur++;
        start_iface();
        break;
    default: break;
    }
}

/* ------------------------------------------------------------ run */
static void run(uint32_t now)
{
    int all_bad = 1;
    for (uint8_t i = 0; i < s.npipes; i++) {
        pipe_t *p = &s.pipe[i];
        if (p->kind == K_NONE) continue;
        if (!p->busy) {
            if ((int32_t)(now - p->next_ms) >= 0) { usbh_intr_start(i, s_rep[i]); p->busy = 1; }
            all_bad = 0;
            continue;
        }
        uint16_t got = 0;
        int r = usbh_intr_poll(i, &got);
        if (r == UH_BUSY) { all_bad = 0; continue; }
        p->busy = 0;
        /* low-speed devices may not be polled faster than every 10 ms
         * (USB 2.0 table 9-13 bInterval); 2 ms minimum for full speed */
        p->next_ms = now + (p->ifc.interval < 2u ? 2u : p->ifc.interval);
        if (r == UH_OK) {
            p->errs = 0;
            s.reports++;
            if (p->kind == K_KEYBOARD) keyboard_report(p, s_rep[i], got, now);
            else mouse_report(p, s_rep[i], got);
        } else if (r == UH_NAK) {
            p->errs = 0;
        } else if (++p->errs >= RUN_ERR_MAX) {
            p->kind = K_NONE;                       /* this interface stopped working */
            continue;
        }
        all_bad = 0;
    }
    if (all_bad) { fail("device stopped answering"); return; }
    /* keyboard auto-repeat of the newest key */
    if (s.rep_key && (int32_t)(now - s.rep_next) >= 0) {
        push(HID_EV_KEY_REPEAT, s.rep_key, s.rep_mods, 0);
        s.rep_next = now + REPEAT_NEXT_MS;
    }
}

/* ------------------------------------------------------------ public */
void hid_attach(uint32_t now)
{
    (void)now;
    usbh_xfer_abort();
    memset(&s, 0, sizeof s);
    s.err = "";
    s.mps0 = 8u;                                    /* every device accepts 8 until we know more */
    go(S_DEV8);
}

void hid_detach(void)
{
    usbh_xfer_abort();
    uint8_t h = s.q_head, t = s.q_tail;
    hid_event_t q[EVQ_LEN];
    memcpy(q, s.q, sizeof q);
    memset(&s, 0, sizeof s);                        /* (queued events survive: key-ups) */
    memcpy(s.q, q, sizeof q);
    s.q_head = h; s.q_tail = t;
    s.err = "";
}

void hid_poll(uint32_t now)
{
    if (s.step == S_IDLE || s.step == S_FAIL) return;
    if (s.wait) {
        if ((int32_t)(now - s.wait_until) < 0) return;
        s.wait = 0;
    }
    if (s.step == S_RUN) { run(now); return; }
    if (!s.ctrl_busy) { issue(); return; }
    uint16_t got = 0;
    int r = usbh_ctrl_poll(&got);
    if (r == UH_BUSY) return;
    s.ctrl_busy = 0;
    step_done(r, got, now);
}

hid_state_t hid_state(void)
{
    if (s.step == S_IDLE) return HID_ST_NONE;
    if (s.step == S_FAIL) return HID_ST_FAILED;
    return s.step == S_RUN ? HID_ST_READY : HID_ST_ENUM;
}

static int has(uint8_t kind)
{
    if (s.step != S_RUN) return 0;
    for (uint8_t i = 0; i < s.npipes; i++) if (s.pipe[i].kind == kind) return 1;
    return 0;
}
int         hid_has_keyboard(void) { return has(K_KEYBOARD); }
int         hid_has_mouse(void)    { return has(K_MOUSE); }
uint16_t    hid_vid(void)          { return s.vid; }
uint16_t    hid_pid(void)          { return s.pid; }
const char *hid_error(void)        { return s.err ? s.err : ""; }
uint32_t    hid_reports(void)      { return s.reports; }
