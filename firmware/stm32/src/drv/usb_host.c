/* usb_host.c -- see usb_host.h
 * usb_host.c —— 见 usb_host.h
 *
 * OTG_FS as a USB host for one keyboard / mouse, polled from the main loop.
 * 把 OTG_FS 用作 USB 主机，连接一个键盘 / 鼠标，在主循环中轮询。
 *
 * Power-up (RM0090 34.17.1 core init p. 1323, 34.17.2 host init p. 1324):
 *   usbh_start()  clock + core reset, FHMOD (forced host mode), then the
 *                 core needs 25 ms before it may be programmed (GUSBCFG
 *                 FHMOD, p. 1263) -> PH_MODE_WAIT, finished in usbh_port_poll():
 *   host_init()   48 MHz PHY clock (HCFG.FSLSPCS = 01), frame interval,
 *                 FIFO sizes, port power bit (HPRT.PPWR)
 * 上电流程（RM0090 34.17.1 内核初始化 p. 1323，34.17.2 主机初始化 p. 1324）：
 *   usbh_start()：使能时钟 + 内核复位，设置 FHMOD（强制主机模式），之后内核需要
 *                 25 ms 才能被配置（GUSBCFG FHMOD，p. 1263）-> 进入 PH_MODE_WAIT，
 *                 由 usbh_port_poll() 完成后续步骤：
 *   host_init()： 48 MHz PHY 时钟（HCFG.FSLSPCS = 01）、帧间隔、FIFO 大小、
 *                 端口电源位（HPRT.PPWR）。
 *
 * Port (usbh_port_poll, USB 2.0 7.1.7.3 and 7.1.7.5):
 *
 *   P_WAIT --PCSTS=1--> P_DEBOUNCE --100 ms--> P_RESET --60 ms--> P_ENABLE
 *      ^                    |  (unplugged)       (PRST=1)  (PRST=0)   |
 *      +--------------------+                                         |
 *      |          speed / clock mismatch: change FSLSPCS, reset again |
 *      |                                                              v
 *      +---------------- unplugged (PCSTS=0) ------- P_READY <--20 ms-- P_RECOVER
 *
 * 端口状态机（usbh_port_poll，USB 2.0 7.1.7.3 与 7.1.7.5）：检测到连接（PCSTS=1）后
 * 从 P_WAIT 进入 P_DEBOUNCE（消抖）；100 ms 后进入 P_RESET（PRST=1）；60 ms 后
 * 释放复位（PRST=0）进入 P_ENABLE；若速度与 PHY 时钟不匹配，则修改 FSLSPCS 并重新
 * 复位；否则进入 P_RECOVER，20 ms 后到达 P_READY。任何阶段拔出（PCSTS=0）都回到
 * P_WAIT。
 *
 * A low-speed device needs the 6 MHz PHY clock (HCFG.FSLSPCS = 10, HFIR =
 * 6000 clocks per 1 ms frame); after changing FSLSPCS the port must be reset
 * again (RM0090 34.17.2 step 11, p. 1324). Full speed: 48 MHz, HFIR 48000.
 * 低速设备需要 6 MHz 的 PHY 时钟（HCFG.FSLSPCS = 10，HFIR = 每个 1 ms 帧 6000 个
 * 时钟）；修改 FSLSPCS 后必须重新复位端口（RM0090 34.17.2 step 11，p. 1324）。
 * 全速：48 MHz，HFIR 48000。
 *
 * Transfers (RM0090 34.17.4 "Host programming model", pp. 1325-1341):
 *   - program HCTSIZ (bytes, packets, first data PID) and HCCHAR (device
 *     address, endpoint, direction, type, max packet), set CHENA
 *   - OUT: write the packet into the channel's FIFO (word writes)
 *   - IN:  packets arrive in the shared RX FIFO; GRXSTSP tells which channel
 *     and how many bytes (PKTSTS 0010 = data). After each full packet the
 *     channel is enabled again for the next one (fig. 399, p. 1331)
 *   - the result shows in HCINT: XFRC done, NAK busy, STALL refused,
 *     TXERR/BBERR/DTERR/FRMOR transmission problems
 *   - then the channel is halted (CHDIS + CHENA) and we wait for CHH
 *     before using it again (p. 1325 "Halting a channel")
 * 传输（RM0090 34.17.4 "Host programming model"，pp. 1325-1341）：
 *   - 配置 HCTSIZ（字节数、包数、第一个数据 PID）和 HCCHAR（设备地址、端点、方向、
 *     类型、最大包长），置位 CHENA
 *   - OUT：把数据包写入该通道的 FIFO（按字写入）
 *   - IN：数据包到达共享的 RX FIFO；GRXSTSP 指出属于哪个通道、有多少字节
 *     （PKTSTS 0010 = 数据）。每收到一个满包后，再次使能通道以接收下一个包
 *     （fig. 399，p. 1331）
 *   - 结果体现在 HCINT 中：XFRC 完成，NAK 忙，STALL 被拒绝，
 *     TXERR/BBERR/DTERR/FRMOR 传输出错
 *   - 然后停止通道（CHDIS + CHENA），并等待 CHH 之后才能再次使用
 *     （p. 1325 "Halting a channel"）
 * A NAK on a control transfer means "not ready yet": the channel is halted
 * and enabled again (retry) until the step's time limit. A NAK on an
 * interrupt IN means "no new report" and ends that poll (UH_NAK).
 * 控制传输中的 NAK 表示"尚未就绪"：停止通道后再次使能（重试），直到超过该阶段的
 * 时间限制。中断 IN 上的 NAK 表示"没有新报告"，本次轮询结束（UH_NAK）。
 *
 * Interrupt IN timing: the channel must be enabled with HCCHAR.ODDFRM set
 * to the parity of the NEXT frame (p. 1336 step a); HFNUM gives the
 * current frame number.
 * 中断 IN 的时序：使能通道时 HCCHAR.ODDFRM 必须设为"下一帧"的奇偶性
 * （p. 1336 step a）；HFNUM 给出当前帧号。
 *
 * HINT: if a device never enumerates, the console command "usb" shows the
 *       port state, speed and error count. A port that keeps going back to
 *       P_WAIT means VBUS collapses (current limit, bad cable) or D+/D- are
 *       swapped; "usb errors" growing with TXERR means a bad connection.
 * 提示：如果设备始终无法枚举，控制台命令 "usb" 会显示端口状态、速度和错误计数。
 *       端口不断回到 P_WAIT 说明 VBUS 跌落（限流、线缆不良）或 D+/D- 接反；
 *       "usb errors" 随 TXERR 增长说明连接不良。
 * HINT: RM0090 34.17.4 pseudo-code (pp. 1328-1336) is the reference for
 *       every case handled in ch_poll().
 * 提示：ch_poll() 中处理的每种情况都以 RM0090 34.17.4 的伪代码（pp. 1328-1336）
 *       为参考。
 */
#include "usb_host.h"
#include "usb_hid.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include "debug.h"

/* ------------------------------------------------------------ registers */
#define OTG     USB_OTG_FS
#define HOST    ((USB_OTG_HostTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_BASE))
#define HPRT    (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_PORT_BASE))
#define HC(n)   ((USB_OTG_HostChannelTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_CHANNEL_BASE + (n) * USB_OTG_HOST_CHANNEL_SIZE))
#define FIFO(n) (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_FIFO_BASE + (n) * USB_OTG_FIFO_SIZE))
#define PCGCCTL (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_PCGCCTL_BASE))

/* HPRT bits that are cleared by writing 1 (rc_w1, p. 1283-1285). PENA is
 * one of them: writing 1 back DISABLES the port. Every read-modify-write of
 * HPRT must mask them out.
 * HPRT 中写 1 清除的位（rc_w1，p. 1283-1285）。PENA 也是其中之一：把 1 写回去会
 * "禁用"端口。对 HPRT 的每次读-改-写都必须屏蔽这些位。 */
#define HPRT_W1C    (USB_OTG_HPRT_PENA | USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG)
static uint32_t hprt_rw(void) { return HPRT & ~HPRT_W1C; }

/* FIFO sizes in 32-bit words; the OTG_FS has 1.25 KB = 320 words (34.12).
 * RX: 1 packet of 64 bytes + status words with room to spare.
 * Non-periodic TX (SETUP, status OUT) and periodic TX (unused, no
 * interrupt OUT) get 64 words each.
 * FIFO 大小以 32 位字为单位；OTG_FS 共有 1.25 KB = 320 字（34.12）。
 * RX：1 个 64 字节的包 + 状态字，并留有余量。
 * 非周期 TX（SETUP、状态 OUT）和周期 TX（未使用，没有中断 OUT）各分配 64 字。 */
#define RX_WORDS    128u
#define NPTX_WORDS  64u
#define PTX_WORDS   64u

#define CH_CTRL_OUT 0u
#define CH_CTRL_IN  1u
#define CH_INTR(p)  (2u + (p))
#define N_CH        4u

#define EPTYP_CTRL  0u              /* HCCHAR.EPTYP */
#define EPTYP_INTR  3u
#define PID_DATA0   0u              /* HCTSIZ.DPID (p. 1289) */
#define PID_DATA1   2u
#define PID_SETUP   3u
#define PKT_IN_DATA 2u              /* GRXSTSP.PKTSTS (p. 1274) */

#define STEP_LIMIT_MS 600u          /* one control stage: device may NAK up to 500 ms (USB 2.0 9.2.6.4) / 单个控制阶段：设备最多可 NAK 500 ms（USB 2.0 9.2.6.4） */
#define HALT_LIMIT_MS 20u           /* CHH should come within a frame or two / CHH 应在一两帧内到来 */
#define HCINT_ERRS  (USB_OTG_HCINT_TXERR | USB_OTG_HCINT_BBERR | USB_OTG_HCINT_DTERR | USB_OTG_HCINT_FRMOR | USB_OTG_HCINT_AHBERR)

/* ------------------------------------------------------------ state */
enum { PH_OFF, PH_MODE_WAIT, PH_ON };
enum { P_WAIT, P_DEBOUNCE, P_RESET, P_ENABLE, P_RECOVER, P_READY, P_GIVEUP };
enum { CS_IDLE, CS_RUN, CS_HALT };              /* channel state / 通道状态 */
enum { R_RETRY = 9 };                           /* internal result: enable again / 内部结果：再次使能 */

typedef struct {
    uint8_t  state, type, is_in, dev, ep, mps, pid;
    int8_t   res;                               /* result to report after the halt / 停止后要报告的结果 */
    uint8_t *buf;
    uint16_t cap, got, len;
    uint8_t  errs;
    uint32_t t0, t_halt;
    const uint8_t *out;                         /* OUT data (re-sent on retry) / OUT 数据（重试时重新发送） */
} chan_t;

static uint8_t  s_phase, s_port, s_resets, s_low;
static uint32_t s_t_phase, s_t_port;
static uint32_t s_errors;
static chan_t   s_ch[N_CH];

/* control transfer: SETUP -> optional DATA IN -> STATUS
 * 控制传输：SETUP -> 可选的 DATA IN -> STATUS */
enum { C_IDLE, C_SETUP, C_DATA, C_STATUS };
static struct {
    uint8_t  stage, dev, mps0;
    uint8_t  setup[8] __attribute__((aligned(4)));
    uint8_t *data;
    uint16_t len, got;
} s_ctl;

/* interrupt pipes
 * 中断管道 */
static struct { uint8_t dev, ep, mps, pid, open; } s_pipe[2];

/* ------------------------------------------------------------ helpers */
static int wait_clear(__IO uint32_t *reg, uint32_t mask)
{
    for (uint32_t n = 0; n < 200000u; n++) if (!(*reg & mask)) return 0;
    return -1;
}
static int wait_set(__IO uint32_t *reg, uint32_t mask)
{
    for (uint32_t n = 0; n < 200000u; n++) if (*reg & mask) return 0;
    return -1;
}
/* RM0090 OTG_FS_GRSTCTL (p. 1265): flush while AHB idle, wait for the bit to clear
 * RM0090 OTG_FS_GRSTCTL（p. 1265）：在 AHB 空闲时清空 FIFO，并等待该位清零 */
static void flush_fifos(void)
{
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_TXFFLSH | (0x10u << USB_OTG_GRSTCTL_TXFNUM_Pos);   /* all TX FIFOs / 所有 TX FIFO */
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_TXFFLSH);
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_RXFFLSH;
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_RXFFLSH);
}

/* ------------------------------------------------------------ channels */
/* Halt channel n: CHDIS + CHENA queues a "disable" request; the core
 * answers with HCINT.CHH (p. 1325). If the request queue is full, CHDIS
 * alone flushes the queued requests instead.
 * 停止通道 n：CHDIS + CHENA 会排入一个"禁用"请求；内核以 HCINT.CHH 应答
 * （p. 1325）。如果请求队列已满，则只写 CHDIS，改为清空已排队的请求。 */
static void ch_halt(uint8_t n)
{
    chan_t *c = &s_ch[n];
    uint32_t room = c->type == EPTYP_INTR ? (HOST->HPTXSTS & USB_OTG_HPTXSTS_PTXQSAV)
                                          : (OTG->HNPTXSTS & USB_OTG_GNPTXSTS_NPTQXSAV);
    uint32_t v = HC(n)->HCCHAR | USB_OTG_HCCHAR_CHDIS;
    if (room) v |= USB_OTG_HCCHAR_CHENA; else v &= ~USB_OTG_HCCHAR_CHENA;
    HC(n)->HCCHAR = v;
    c->state = CS_HALT;
    c->t_halt = millis();
}

/* Program and enable channel n for one transfer (RM0090 34.17.4
 * "Channel initialization" steps 4-6, p. 1325).
 * 为一次传输配置并使能通道 n（RM0090 34.17.4 "Channel initialization"
 * steps 4-6，p. 1325）。 */
static void ch_go(uint8_t n)
{
    chan_t *c = &s_ch[n];
    uint32_t pkts = c->len ? (c->len + c->mps - 1u) / c->mps : 1u;
    uint32_t bytes = c->is_in ? pkts * c->mps : c->len;     /* IN: whole packets (p. 1289) / IN：整包（p. 1289） */
    HC(n)->HCINT = 0x7FFu;                                  /* clear old flags / 清除旧标志 */
    HC(n)->HCINTMSK = USB_OTG_HCINTMSK_XFRCM | USB_OTG_HCINTMSK_CHHM | USB_OTG_HCINTMSK_STALLM |
                      USB_OTG_HCINTMSK_NAKM | USB_OTG_HCINTMSK_TXERRM | USB_OTG_HCINTMSK_BBERRM |
                      USB_OTG_HCINTMSK_FRMORM | USB_OTG_HCINTMSK_DTERRM | USB_OTG_HCINTMSK_AHBERR;
    HC(n)->HCTSIZ = (bytes << USB_OTG_HCTSIZ_XFRSIZ_Pos) | (pkts << USB_OTG_HCTSIZ_PKTCNT_Pos) |
                    ((uint32_t)c->pid << USB_OTG_HCTSIZ_DPID_Pos);
    uint32_t ch = ((uint32_t)c->mps << USB_OTG_HCCHAR_MPSIZ_Pos) | ((uint32_t)c->ep << USB_OTG_HCCHAR_EPNUM_Pos) |
                  ((uint32_t)c->type << USB_OTG_HCCHAR_EPTYP_Pos) | (1u << USB_OTG_HCCHAR_MC_Pos) |
                  ((uint32_t)c->dev << USB_OTG_HCCHAR_DAD_Pos);
    if (c->is_in) ch |= USB_OTG_HCCHAR_EPDIR;
    /* LSDEV stays 0: it is only for a low-speed device behind a full-speed
     * hub; a low-speed device on our own port runs with the 6 MHz clock.
     * LSDEV 保持为 0：它只用于全速集线器后面的低速设备；直接接在我们端口上的
     * 低速设备使用 6 MHz 时钟运行。 */
    if (c->type == EPTYP_INTR && !(HOST->HFNUM & 1u)) ch |= USB_OTG_HCCHAR_ODDFRM;  /* next frame is odd / 下一帧为奇数帧 */
    HC(n)->HCCHAR = ch | USB_OTG_HCCHAR_CHENA;
    if (!c->is_in && c->len) {                              /* OUT data: whole words into the channel FIFO / OUT 数据：按整字写入通道 FIFO */
        uint32_t w = 0;
        for (uint16_t i = 0; i < c->len; i++) {
            w |= (uint32_t)c->out[i] << (8u * (i & 3u));
            if ((i & 3u) == 3u || i + 1u == c->len) { FIFO(n) = w; w = 0; }
        }
    }
    c->state = CS_RUN;
}

static void ch_start(uint8_t n, uint8_t dev, uint8_t ep, uint8_t type, uint8_t is_in, uint8_t mps,
                     uint8_t pid, uint8_t *buf, const uint8_t *out, uint16_t len)
{
    chan_t *c = &s_ch[n];
    c->dev = dev; c->ep = ep; c->type = type; c->is_in = is_in;
    c->mps = mps ? mps : 8u; c->pid = pid;
    c->buf = buf; c->cap = is_in ? len : 0u; c->got = 0; c->len = len;
    c->out = out; c->errs = 0; c->res = UH_ERR;
    c->t0 = millis();
    ch_go(n);
}

/* Pop everything waiting in the shared RX FIFO (fig. 397, p. 1327). Only
 * PKTSTS 0010 (IN data) carries bytes; "transfer completed" and "channel
 * halted" entries are just popped, which lets the core raise XFRC / CHH.
 * 弹出共享 RX FIFO 中等待的所有条目（fig. 397，p. 1327）。只有 PKTSTS 0010
 * （IN 数据）携带字节；"传输完成"和"通道已停止"条目只需弹出，这样内核才会置起
 * XFRC / CHH。 */
static void rx_drain(void)
{
    for (int k = 0; k < 8 && (OTG->GINTSTS & USB_OTG_GINTSTS_RXFLVL); k++) {
        uint32_t st = OTG->GRXSTSP;
        uint32_t n = st & USB_OTG_GRXSTSP_EPNUM;             /* CHNUM in host mode / 主机模式下即 CHNUM */
        uint32_t bytes = (st & USB_OTG_GRXSTSP_BCNT) >> USB_OTG_GRXSTSP_BCNT_Pos;
        uint32_t sts = (st & USB_OTG_GRXSTSP_PKTSTS) >> USB_OTG_GRXSTSP_PKTSTS_Pos;
        if (sts != PKT_IN_DATA || !bytes) continue;
        chan_t *c = n < N_CH ? &s_ch[n] : 0;
        for (uint32_t i = 0; i < bytes; i += 4u) {
            uint32_t w = FIFO(0);                           /* any FIFO address pops the RX FIFO / 读任意 FIFO 地址都会弹出 RX FIFO */
            for (uint32_t b = 0; b < 4u && i + b < bytes; b++)
                if (c && c->got + i + b < c->cap) c->buf[c->got + i + b] = (uint8_t)(w >> (8u * b));
        }
        if (!c) continue;
        c->got = (uint16_t)(c->got + bytes);
        /* full packet and more expected: ask for the next one (fig. 399 step e)
         * 收到满包且还有后续：请求下一个包（fig. 399 step e） */
        if (bytes == c->mps && (HC(n)->HCTSIZ & USB_OTG_HCTSIZ_PKTCNT))
            HC(n)->HCCHAR = (HC(n)->HCCHAR & ~USB_OTG_HCCHAR_CHDIS) | USB_OTG_HCCHAR_CHENA;
    }
}

/* Advance channel n; returns UH_BUSY or the final UH_xxx (once).
 * 推进通道 n 的状态；返回 UH_BUSY 或最终的 UH_xxx（只返回一次）。 */
static int ch_poll(uint8_t n)
{
    chan_t *c = &s_ch[n];
    if (c->state == CS_IDLE) return UH_ERR;
    rx_drain();
    uint32_t f = HC(n)->HCINT;
    uint32_t now = millis();

    if (c->state == CS_RUN) {
        if (f & USB_OTG_HCINT_XFRC) {
            HC(n)->HCINT = USB_OTG_HCINT_XFRC | USB_OTG_HCINT_ACK | USB_OTG_HCINT_NAK;
            c->res = UH_OK;
            if (c->type == EPTYP_INTR) { c->state = CS_IDLE; return UH_OK; }   /* PKTCNT 0: free (p. 1334) / PKTCNT 为 0：通道空闲（p. 1334） */
            ch_halt(n);                                     /* bulk/control: disable after XFRC (p. 1332 i) / 批量/控制：XFRC 之后禁用（p. 1332 i） */
        } else if (f & USB_OTG_HCINT_STALL) {
            c->res = UH_STALL;
            ch_halt(n);
        } else if (f & USB_OTG_HCINT_NAK) {
            c->res = c->type == EPTYP_INTR ? UH_NAK : (now - c->t0 < STEP_LIMIT_MS ? R_RETRY : UH_ERR);
            ch_halt(n);
        } else if (f & HCINT_ERRS) {
            s_errors++;
            /* control: 3 tries per transfer (p. 1330 "error count == 3");
             * interrupt: report it, the next poll is a new try anyway
             * 控制传输：每次传输尝试 3 次（p. 1330 "error count == 3"）；
             * 中断传输：直接报告，下一次轮询本来就是一次新的尝试 */
            c->res = (c->type != EPTYP_INTR && ++c->errs < 3u) ? R_RETRY : UH_ERR;
            ch_halt(n);
        } else if (now - c->t0 > STEP_LIMIT_MS) {
            c->res = UH_ERR;                                /* device silent (unplugged mid-transfer) / 设备无响应（传输中途被拔出） */
            ch_halt(n);
        }
        if (c->state == CS_RUN) return UH_BUSY;
        HC(n)->HCINT = f & ~USB_OTG_HCINT_CHH;              /* clear what we handled / 清除已处理的标志 */
    }
    /* CS_HALT: wait for the core to confirm
     * CS_HALT：等待内核确认 */
    f = HC(n)->HCINT;
    if (!(f & USB_OTG_HCINT_CHH)) {
        if (now - c->t_halt < HALT_LIMIT_MS) return UH_BUSY;
        s_errors++;                                         /* never confirmed: use it anyway / 始终未确认：仍然继续使用 */
    }
    HC(n)->HCINT = 0x7FFu;
    if (c->res == R_RETRY) {
        if (c->is_in) {                                     /* IN: same sizes, enable again / IN：大小不变，再次使能 */
            HC(n)->HCCHAR = (HC(n)->HCCHAR & ~USB_OTG_HCCHAR_CHDIS) | USB_OTG_HCCHAR_CHENA;
            c->state = CS_RUN;
        } else {
            ch_go(n);                                       /* OUT: program it again, rewrite the data / OUT：重新配置并重写数据 */
        }
        return UH_BUSY;
    }
    c->state = CS_IDLE;
    return c->res;
}

/* ------------------------------------------------------------ transfer API (usb_hid.h) */
void usbh_ctrl_start(uint8_t dev, uint8_t mps0, const uint8_t setup[8], uint8_t *data)
{
    for (int i = 0; i < 8; i++) s_ctl.setup[i] = setup[i];
    s_ctl.dev = dev; s_ctl.mps0 = mps0; s_ctl.data = data;
    s_ctl.len = (uint16_t)(setup[6] | (setup[7] << 8));
    s_ctl.got = 0;
    s_ctl.stage = C_SETUP;
    /* SETUP stage: the 8 request bytes with PID SETUP (HCTSIZ.DPID = 3, RM0090 p. 1332)
     * SETUP 阶段：以 PID SETUP 发送 8 个请求字节（HCTSIZ.DPID = 3，RM0090 p. 1332） */
    ch_start(CH_CTRL_OUT, dev, 0, EPTYP_CTRL, 0, mps0, PID_SETUP, 0, s_ctl.setup, 8);
}

int usbh_ctrl_poll(uint16_t *got)
{
    if (s_ctl.stage == C_IDLE) return UH_ERR;
    uint8_t n = s_ctl.stage == C_SETUP || (s_ctl.stage == C_STATUS && s_ctl.len) ? CH_CTRL_OUT : CH_CTRL_IN;
    int r = ch_poll(n);
    if (r == UH_BUSY) return UH_BUSY;
    if (r != UH_OK) { s_ctl.stage = C_IDLE; return r; }
    switch (s_ctl.stage) {
    case C_SETUP:
        if (s_ctl.len) {                                    /* data IN stage starts with DATA1 / 数据 IN 阶段以 DATA1 开始 */
            s_ctl.stage = C_DATA;
            ch_start(CH_CTRL_IN, s_ctl.dev, 0, EPTYP_CTRL, 1, s_ctl.mps0, PID_DATA1, s_ctl.data, 0, s_ctl.len);
        } else {                                            /* no data: status is an IN zero-length packet / 无数据：状态阶段为 IN 零长度包 */
            s_ctl.stage = C_STATUS;
            ch_start(CH_CTRL_IN, s_ctl.dev, 0, EPTYP_CTRL, 1, s_ctl.mps0, PID_DATA1, 0, 0, 0);
        }
        return UH_BUSY;
    case C_DATA:
        s_ctl.got = s_ch[CH_CTRL_IN].got > s_ctl.len ? s_ctl.len : s_ch[CH_CTRL_IN].got;
        s_ctl.stage = C_STATUS;                             /* status after IN data: OUT zero-length, DATA1 / IN 数据后的状态阶段：OUT 零长度包，DATA1 */
        ch_start(CH_CTRL_OUT, s_ctl.dev, 0, EPTYP_CTRL, 0, s_ctl.mps0, PID_DATA1, 0, 0, 0);
        return UH_BUSY;
    default:                                                /* C_STATUS */
        s_ctl.stage = C_IDLE;
        *got = s_ctl.got;
        return UH_OK;
    }
}

void usbh_intr_open(uint8_t pipe, uint8_t dev, uint8_t ep, uint8_t mps)
{
    if (pipe > 1u) return;
    s_pipe[pipe].dev = dev; s_pipe[pipe].ep = ep; s_pipe[pipe].mps = mps;
    s_pipe[pipe].pid = PID_DATA0;                           /* after SET_CONFIGURATION: DATA0 (USB 2.0 9.1.1.5, p. 271) / SET_CONFIGURATION 之后：DATA0（USB 2.0 9.1.1.5，p. 271） */
    s_pipe[pipe].open = 1;
}

void usbh_intr_start(uint8_t pipe, uint8_t *buf)
{
    if (pipe > 1u || !s_pipe[pipe].open) return;
    ch_start(CH_INTR(pipe), s_pipe[pipe].dev, s_pipe[pipe].ep, EPTYP_INTR, 1, s_pipe[pipe].mps,
             s_pipe[pipe].pid, buf, 0, s_pipe[pipe].mps);
}

int usbh_intr_poll(uint8_t pipe, uint16_t *got)
{
    if (pipe > 1u) return UH_ERR;
    int r = ch_poll(CH_INTR(pipe));
    if (r == UH_OK) {
        s_pipe[pipe].pid = s_pipe[pipe].pid == PID_DATA0 ? PID_DATA1 : PID_DATA0;   /* toggle per packet / 每包翻转 */
        *got = s_ch[CH_INTR(pipe)].got;
    }
    return r;
}

void usbh_xfer_abort(void)
{
    for (uint8_t n = 0; n < N_CH; n++) {
        if (s_ch[n].state != CS_IDLE && s_phase == PH_ON) {
            ch_halt(n);
            for (int k = 0; k < 2000 && !(HC(n)->HCINT & USB_OTG_HCINT_CHH); k++) rx_drain();  /* < ~1 ms / 约小于 1 ms */
            HC(n)->HCINT = 0x7FFu;
        }
        s_ch[n].state = CS_IDLE;
    }
    s_ctl.stage = C_IDLE;
    s_pipe[0].open = s_pipe[1].open = 0;
}

/* ------------------------------------------------------------ power */
void usbh_start(void)
{
    if (s_phase != PH_OFF) return;
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
    RCC->AHB2RSTR |= RCC_AHB2RSTR_OTGFSRST;
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_OTGFSRST;
    gpio_af(PIN_USB_DM, 10u, GPIO_SPEED_HIGH);
    gpio_af(PIN_USB_DP, 10u, GPIO_SPEED_HIGH);

    NVIC_DisableIRQ(OTG_FS_IRQn);                   /* polled: no interrupt in host mode / 轮询方式：主机模式下不用中断 */
    OTG->GAHBCFG &= ~USB_OTG_GAHBCFG_GINT;
    OTG->GUSBCFG |= USB_OTG_GUSBCFG_PHYSEL;         /* embedded full-speed PHY / 内置全速 PHY */
    if (wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL) == 0) {
        OTG->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;      /* core soft reset / 内核软复位 */
        (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_CSRST);
    }
    /* transceiver on; VBUS sensing off: our 5 V comes from a switch that
     * usb_port.c controls, not from the OTG_FS VBUS pin
     * 打开收发器；关闭 VBUS 检测：我们的 5 V 来自 usb_port.c 控制的电源开关，
     * 而不是 OTG_FS 的 VBUS 引脚 */
    OTG->GCCFG = USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS;
    OTG->GUSBCFG = (OTG->GUSBCFG & ~(USB_OTG_GUSBCFG_FDMOD | USB_OTG_GUSBCFG_TRDT)) |
                   USB_OTG_GUSBCFG_FHMOD | (6u << USB_OTG_GUSBCFG_TRDT_Pos);
    for (uint8_t n = 0; n < N_CH; n++) s_ch[n].state = CS_IDLE;
    s_ctl.stage = C_IDLE;
    s_pipe[0].open = s_pipe[1].open = 0;
    s_t_phase = millis();
    s_phase = PH_MODE_WAIT;
    s_port = P_WAIT;
    s_low = 0;
    LOGI("usbh", "host mode on");
}

/* Host init (RM0090 34.17.2, p. 1324), after the 25 ms mode switch.
 * 主机初始化（RM0090 34.17.2，p. 1324），在 25 ms 模式切换之后进行。 */
static void host_init(void)
{
    PCGCCTL = 0;                                    /* PHY clock running / PHY 时钟运行 */
    HOST->HCFG = (HOST->HCFG & ~USB_OTG_HCFG_FSLSPCS) | (1u << USB_OTG_HCFG_FSLSPCS_Pos);   /* 48 MHz */
    HOST->HFIR = 48000u;                            /* 1 ms frames at 48 MHz / 48 MHz 下 1 ms 一帧 */
    OTG->GRXFSIZ = RX_WORDS;
    OTG->DIEPTXF0_HNPTXFSIZ = (NPTX_WORDS << 16) | RX_WORDS;                    /* depth | start / 深度 | 起始地址 */
    OTG->HPTXFSIZ = (PTX_WORDS << 16) | (RX_WORDS + NPTX_WORDS);
    flush_fifos();
    for (uint8_t n = 0; n < 8u; n++) { HC(n)->HCINT = 0xFFFFFFFFu; HC(n)->HCINTMSK = 0; }
    HOST->HAINTMSK = 0;
    OTG->GINTMSK = 0;                               /* everything polled / 全部轮询 */
    OTG->GINTSTS = 0xBFFFFFFFu;
    HPRT = hprt_rw() | USB_OTG_HPRT_PPWR;           /* port power (the real 5 V: usb_port.c) / 端口电源位（真正的 5 V 由 usb_port.c 控制） */
    s_phase = PH_ON;
}

void usbh_stop(void)
{
    if (s_phase == PH_OFF) return;
    usbh_xfer_abort();
    if (s_phase == PH_ON) HPRT = hprt_rw() & ~USB_OTG_HPRT_PPWR;
    OTG->GCCFG = 0;                                 /* transceiver off / 关闭收发器 */
    RCC->AHB2ENR &= ~RCC_AHB2ENR_OTGFSEN;
    gpio_in(PIN_USB_DM, 0);
    gpio_in(PIN_USB_DP, 0);
    s_phase = PH_OFF;
    s_port = P_WAIT;
    LOGI("usbh", "host mode off");
}

int usbh_running(void)      { return s_phase != PH_OFF; }
int usbh_device_ready(void) { return s_phase == PH_ON && s_port == P_READY; }
int usbh_low_speed(void)    { return s_low; }
uint32_t usbh_errors(void)  { return s_errors; }

/* ------------------------------------------------------------ port */
static void port_reset_start(uint32_t now)
{
    HPRT = hprt_rw() | USB_OTG_HPRT_PRST;           /* SE0 on the bus / 总线上输出 SE0 */
    s_t_port = now;
    s_port = P_RESET;
}

int usbh_port_poll(uint32_t now)
{
    if (s_phase == PH_OFF) return USBH_EV_NONE;
    if (s_phase == PH_MODE_WAIT) {
        if (now - s_t_phase < 30u) return USBH_EV_NONE;     /* 25 ms after FHMOD / FHMOD 之后 25 ms */
        host_init();
    }
    uint32_t h = HPRT;
    if (h & (USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG))     /* acknowledge changes / 确认（清除）变化标志 */
        HPRT = (h & ~HPRT_W1C) | (h & (USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG));
    int connected = (h & USB_OTG_HPRT_PCSTS) != 0;

    if (!connected && s_port != P_WAIT) {           /* unplugged at any stage / 任意阶段被拔出 */
        int was_ready = s_port == P_READY;
        usbh_xfer_abort();
        if (s_port == P_RESET) HPRT = hprt_rw() & ~USB_OTG_HPRT_PRST;
        s_port = P_WAIT;
        if (was_ready) LOGI("usbh", "device unplugged");
        return was_ready ? USBH_EV_DETACHED : USBH_EV_NONE;
    }
    switch (s_port) {
    case P_WAIT:
        if (connected) { s_t_port = now; s_port = P_DEBOUNCE; s_resets = 0; }
        break;
    case P_DEBOUNCE:                                /* TATTDB: 100 ms (USB 2.0 p. 178) / TATTDB：100 ms（USB 2.0 p. 178） */
        if (now - s_t_port >= 100u) port_reset_start(now);
        break;
    case P_RESET:                                   /* TDRSTR: >= 50 ms from a root port (p. 181) / TDRSTR：根端口发出时 >= 50 ms（p. 181） */
        if (now - s_t_port >= 60u) {
            HPRT = hprt_rw() & ~USB_OTG_HPRT_PRST;
            s_t_port = now;
            s_port = P_ENABLE;
        }
        break;
    case P_ENABLE:
        if (h & USB_OTG_HPRT_PENA) {
            uint32_t spd = (h & USB_OTG_HPRT_PSPD) >> USB_OTG_HPRT_PSPD_Pos;   /* 1 full, 2 low / 1 全速，2 低速 */
            uint32_t want = spd == 2u ? 2u : 1u;                               /* FSLSPCS 6 / 48 MHz */
            s_low = spd == 2u;
            HOST->HFIR = s_low ? 6000u : 48000u;
            if (((HOST->HCFG & USB_OTG_HCFG_FSLSPCS) >> USB_OTG_HCFG_FSLSPCS_Pos) != want) {
                /* PHY clock must match the device speed; changing it needs a
                 * new port reset (RM0090 34.17.2 step 11)
                 * PHY 时钟必须与设备速度匹配；修改它需要重新复位端口
                 * （RM0090 34.17.2 step 11） */
                HOST->HCFG = (HOST->HCFG & ~USB_OTG_HCFG_FSLSPCS) | (want << USB_OTG_HCFG_FSLSPCS_Pos);
                if (++s_resets > 3u) { s_port = P_GIVEUP; break; }
                port_reset_start(now);
                break;
            }
            s_t_port = now;
            s_port = P_RECOVER;
            LOGI("usbh", "%s-speed device", s_low ? "low" : "full");
        } else if (now - s_t_port > 200u) {         /* port did not enable: reset again / 端口未使能：再次复位 */
            if (++s_resets > 3u) { s_port = P_GIVEUP; LOGE("usbh", "port does not enable"); break; }
            port_reset_start(now);
        }
        break;
    case P_RECOVER:                                 /* TRSTRCY: 10 ms (p. 179) + margin / TRSTRCY：10 ms（p. 179）+ 余量 */
        if (now - s_t_port >= 20u) { s_port = P_READY; return USBH_EV_ATTACHED; }
        break;
    default:                                        /* P_READY, P_GIVEUP: until unplugged / P_READY、P_GIVEUP：保持到被拔出 */
        break;
    }
    return USBH_EV_NONE;
}
