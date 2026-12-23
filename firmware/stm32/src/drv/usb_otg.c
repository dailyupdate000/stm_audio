/* usb_otg.c -- see usb_otg.h
 * usb_otg.c —— 参见 usb_otg.h
 *
 * Register-level driver for the OTG_FS core in device mode (RM0090 chapter
 * 34 "USB on-the-go full-speed", sections 34.17 programming model). No HAL.
 * No DMA: the CPU copies packets to / from the core's 1.25 KB FIFO RAM.
 * OTG_FS 内核在设备模式下的寄存器级驱动（RM0090 第 34 章
 * "USB on-the-go full-speed"，34.17 节编程模型）。不使用 HAL。
 * 不使用 DMA：由 CPU 在内核的 1.25 KB FIFO RAM 与内存之间拷贝数据包。
 *
 * The full story, with pictures, is in docs/usb_drive.md (sections 4-6). Page
 * numbers below ("p. 1263") are PDF pages of RM0090 rev 23
 * (RM0090_STM32F407_reference_manual.pdf; not in the repository: download it
 * from st.com, or get it offline with tools/offline/fetch_offline_kit.ps1). RM0090 covers both chips of this project (STM32F429
 * on the PCB, STM32F407 on the Discovery board); OTG_FS is the same in both.
 * 完整说明（带图）见 docs/usb_drive.md（第 4-6 节）。下文中的页码
 * （"p. 1263"）是 RM0090 rev 23（RM0090_STM32F407_reference_manual.pdf）的
 * PDF 页码；该文件不在仓库中，请从 st.com 下载，或用
 * tools/offline/fetch_offline_kit.ps1 离线获取。RM0090 涵盖本项目的两款芯片
 * （PCB 上的 STM32F429，Discovery 板上的 STM32F407）；两者的 OTG_FS 相同。
 *
 * A few USB words used below:
 *   endpoint (EP)  a numbered data channel of the device. EP0 = control
 *                  (descriptors, address, configuration), always there.
 *                  EP1 IN (0x81, device -> computer) and EP1 OUT (0x01,
 *                  computer -> device) = bulk endpoints of the drive.
 *   IN / OUT       always seen from the computer: IN = to the computer.
 *   packet         at most 64 bytes on a full-speed bulk / control endpoint.
 *   transfer       one or more packets; it ends with a "short" packet
 *                  (< 64 bytes) or when the programmed size is reached.
 *   NAK / STALL    "not now, ask again" / "error, stop" answers to the
 *                  computer. A STALL on a bulk endpoint stays until the
 *                  computer clears it with CLEAR_FEATURE(ENDPOINT_HALT).
 *   SETUP          the 8-byte request that starts every control transfer.
 * 下文用到的几个 USB 术语：
 *   端点（endpoint，EP）  设备上带编号的数据通道。EP0 = 控制端点
 *                  （描述符、地址、配置），始终存在。
 *                  EP1 IN（0x81，设备 -> 电脑）和 EP1 OUT（0x01，
 *                  电脑 -> 设备）= 该存储设备的批量（bulk）端点。
 *   IN / OUT       总是从电脑的角度看：IN = 发往电脑。
 *   数据包（packet） 全速批量/控制端点上最多 64 字节。
 *   传输（transfer） 一个或多个数据包；以“短”包（< 64 字节）结束，
 *                  或在达到预设长度时结束。
 *   NAK / STALL    给电脑的应答：“现在不行，稍后再问” / “出错，停止”。
 *                  批量端点上的 STALL 会一直保持，直到电脑用
 *                  CLEAR_FEATURE(ENDPOINT_HALT) 清除它。
 *   SETUP          开始每次控制传输的 8 字节请求。
 *
 * FIFO RAM (320 words of 4 bytes), set up in core_init():
 *     RX (all OUT endpoints + SETUP) 128 words   512 B = 8 packets
 *     EP0 TX                          16 words    64 B = 1 packet
 *     EP1 TX                         128 words   512 B = 8 packets
 * FIFO RAM（320 个 4 字节字），在 core_init() 中划分（见上表：RX 供所有
 * OUT 端点和 SETUP 共用，EP0 TX 可容纳 1 个包，EP1 TX 可容纳 8 个包）。
 *
 * Who does what:
 *   OTG_FS_IRQHandler (priority 6, below audio DMA 1/2 and Bluetooth UART 5)
 *     - bus reset, enumeration speed, suspend / wake-up
 *     - EP0: SETUP packets -> usb_std_setup() -> reply / stall (all < 64 B)
 *     - EP1 OUT: copies received packets into the buffer given by
 *       usbd_out_start(); "transfer complete" -> usbd_out_done()
 *     - EP1 IN: fills the TX FIFO from the buffer given by usbd_in_start()
 *       whenever it is half empty; "transfer complete" -> usbd_in_done()
 *   main loop: usb_poll() -> msc_poll() (SCSI commands and SD card access)
 * So enumeration keeps working while the main loop is busy (e.g. 300 ms of
 * practice analysis), and the slow SD access never runs inside an interrupt.
 * 分工：
 *   OTG_FS_IRQHandler（优先级 6，低于音频 DMA 1/2 和蓝牙 UART 5）
 *     - 总线复位、枚举速度、挂起/唤醒
 *     - EP0：SETUP 包 -> usb_std_setup() -> 应答/STALL（都 < 64 B）
 *     - EP1 OUT：把收到的包拷贝到 usbd_out_start() 提供的缓冲区；
 *       “传输完成” -> usbd_out_done()
 *     - EP1 IN：每当 TX FIFO 半空时，从 usbd_in_start() 提供的缓冲区
 *       填充它；“传输完成” -> usbd_in_done()
 *   主循环：usb_poll() -> msc_poll()（SCSI 命令和 SD 卡访问）
 * 因此即使主循环正忙（例如 300 ms 的练习分析），枚举仍能正常进行，
 * 而缓慢的 SD 访问永远不会在中断中执行。
 *
 * HINT: no reaction at all when plugged in -> check VBUS on PA8 (PCB) /
 *       PA9 (Discovery) with the console `status` ("usb: vbus 1"), then D+ (PA12) must sit
 *       at ~3.3 V once connected (internal 1.5k pull-up). "Unknown device /
 *       descriptor request failed" -> 48 MHz clock (PLLQ) or FIFO setup.
 * 提示：插上后完全没有反应 -> 用控制台 `status` 检查 PA8（PCB）/
 *       PA9（Discovery）上的 VBUS（"usb: vbus 1"），连接后 D+（PA12）应保持
 *       在约 3.3 V（内部 1.5k 上拉）。出现 "Unknown device /
 *       descriptor request failed" -> 检查 48 MHz 时钟（PLLQ）或 FIFO 配置。
 * HINT: the Discovery board's micro-USB socket CN5 is wired to PA9/PA11/
 *       PA12; its VBUS power switch (PC0) must stay OFF in device mode, which
 *       board_init() does (PC0 high).
 * 提示：Discovery 板的 micro-USB 插座 CN5 连接到 PA9/PA11/PA12；
 *       在设备模式下其 VBUS 电源开关（PC0）必须保持关闭，
 *       board_init() 已经这样做了（PC0 置高）。
 */
#include "usb_otg.h"
#include "usb_std.h"
#include "usb_msc.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include "debug.h"

/* ---- register access (CMSIS has only the base struct for OTG) -----------
 * The OTG_FS block (base 0x5000 0000) is split into areas (RM0090 34.16.1
 * "CSR memory map", p. 1254):
 *   OTG   global registers: mode, reset, interrupt status / mask, FIFO sizes
 *   DEV   device registers: address, connect (SDIS), endpoint interrupt masks
 *   INEP(n) / OUTEP(n)  per-endpoint control (CTL), interrupt (INT) and
 *         transfer size (TSIZ) registers, n = 0..3
 *   FIFO(n)  a 4 KB window per endpoint: every 32-bit WRITE pushes one word
 *         into EP n's TX FIFO, every READ (any n, we use 0) pops one word
 *         from the shared RX FIFO. The address inside the window does not
 *         matter, only the access.
 *   PCGCCTL  power and clock gating (0 = PHY clock running).
 * ---- 寄存器访问（CMSIS 只为 OTG 提供了基本结构体）----
 * OTG_FS 模块（基址 0x5000 0000）分为几个区域（RM0090 34.16.1
 * "CSR memory map"，p. 1254）：
 *   OTG   全局寄存器：模式、复位、中断状态/屏蔽、FIFO 大小
 *   DEV   设备寄存器：地址、连接（SDIS）、端点中断屏蔽
 *   INEP(n) / OUTEP(n)  每个端点的控制（CTL）、中断（INT）和
 *         传输长度（TSIZ）寄存器，n = 0..3
 *   FIFO(n)  每个端点一个 4 KB 窗口：每次 32 位写都把一个字压入
 *         EP n 的 TX FIFO，每次读（任意 n，我们用 0）都从共享的 RX FIFO
 *         弹出一个字。窗口内的具体地址无关紧要，只看访问本身。
 *   PCGCCTL  电源和时钟门控（0 = PHY 时钟运行）。 */
#define OTG         USB_OTG_FS
#define DEV         ((USB_OTG_DeviceTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_DEVICE_BASE))
#define INEP(n)     ((USB_OTG_INEndpointTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_IN_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define OUTEP(n)    ((USB_OTG_OUTEndpointTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_OUT_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define FIFO(n)     (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_FIFO_BASE + (n) * USB_OTG_FIFO_SIZE))
#define PCGCCTL     (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_PCGCCTL_BASE))

/* FIFO RAM split, in 32-bit words (total 320 = 1.25 KB). Rules from RM0090
 * 34.13.1 "FIFO RAM allocation, device mode" (p. 1249):
 *   RX  >= 10 (SETUP) + 1 (global OUT NAK) + 2 x (64/4 + 1) (two packets
 *          back to back) + 1 per OUT endpoint = 47; 128 leaves room for 8.
 *   TX  >= one max-size packet of that endpoint (64 B = 16 words).
 * EP1 gets 8 packets so the interrupt refills it less often.
 * FIFO RAM 的划分，以 32 位字为单位（共 320 = 1.25 KB）。规则来自 RM0090
 * 34.13.1 "FIFO RAM allocation, device mode"（p. 1249）：
 *   RX  >= 10（SETUP）+ 1（全局 OUT NAK）+ 2 x (64/4 + 1)（连续两个包）
 *          + 每个 OUT 端点 1 = 47；取 128 可容纳 8 个包。
 *   TX  >= 该端点的一个最大长度包（64 B = 16 字）。
 * EP1 分配 8 个包的空间，这样中断补充数据的频率更低。 */
#define RX_WORDS    128u
#define EP0_WORDS   16u
#define EP1_WORDS   128u
#define N_EPS       4u                  /* OTG_FS has endpoints 0..3 / OTG_FS 有端点 0..3 */
/* All write-1-to-clear flags of DIEPINTx / DOEPINTx. Bit 7 is left out:
 * in DIEPINT it is TXFE, a read-only "FIFO empty" status (p. 1306).
 * DIEPINTx / DOEPINTx 中所有写 1 清零的标志。不包括 bit 7：
 * 它在 DIEPINT 中是 TXFE，一个只读的“FIFO 空”状态位（p. 1306）。 */
#define EPINT_ALL   0xFB7Fu
#define EPTYP_BULK  2u                  /* DIEPCTL/DOEPCTL EPTYP: 0 control, 1 iso, 2 bulk, 3 interrupt / 0 控制，1 同步，2 批量，3 中断 */
#define IRQ_PRIO    6u                  /* below audio DMA (1/2) and Bluetooth UART (5) / 低于音频 DMA（1/2）和蓝牙 UART（5） */

/* GRXSTSP packet status values (RM0090 OTG_FS_GRXSTSP, device mode, p. 1275):
 *   1 global OUT NAK effective   2 OUT data packet received
 *   3 OUT transfer completed     4 SETUP transaction completed
 *   6 SETUP data packet received
 * Only 2 and 6 carry bytes that must be popped from the FIFO; the others are
 * markers (the matching XFRC / STUP interrupts do the work).
 * GRXSTSP 的包状态值（RM0090 OTG_FS_GRXSTSP，设备模式，p. 1275）：
 *   1 全局 OUT NAK 生效         2 收到 OUT 数据包
 *   3 OUT 传输完成               4 SETUP 事务完成
 *   6 收到 SETUP 数据包
 * 只有 2 和 6 携带必须从 FIFO 中弹出的字节；其余只是标记
 * （由对应的 XFRC / STUP 中断完成实际工作）。 */
#define PKT_OUT_DATA    2u
#define PKT_SETUP_DATA  6u

/* Power-up stages, stepped by usb_poll() (picture: docs/images/usb_connect.svg):
 *   PH_OFF        clock off, pins inputs, computer sees nothing
 *   PH_MODE_WAIT  core reset and forced to device mode, waiting >= 25 ms
 *   PH_ON         registers set, D+ pull-up on, interrupt running
 * 上电阶段，由 usb_poll() 逐步推进（图示：docs/images/usb_connect.svg）：
 *   PH_OFF        时钟关闭，引脚为输入，电脑看不到任何设备
 *   PH_MODE_WAIT  内核已复位并强制为设备模式，等待 >= 25 ms
 *   PH_ON         寄存器已配置，D+ 上拉打开，中断运行中 */
enum { PH_OFF = 0, PH_MODE_WAIT, PH_ON };

static uint8_t  s_phase;                /* peripheral power-up stage / 外设上电阶段 */
static uint32_t s_t_mode;               /* when device mode was forced (needs 25 ms) / 强制设备模式的时刻（需等待 25 ms） */
static uint8_t  s_enabled = 1;          /* usb_enable(): app allows USB (setting + not held) / usb_enable()：应用允许 USB（设置开启且未被占用） */
static uint8_t  s_vbus, s_vbus_raw;     /* debounced / last raw VBUS pin level / 消抖后的 / 最近一次原始的 VBUS 引脚电平 */
static uint32_t s_vbus_t;               /* when the raw level last changed (ms) / 原始电平上次变化的时刻（ms） */

static usb_std_state_t s_std;           /* config + halt flags, shared with usb_std.c / 配置 + halt 标志，与 usb_std.c 共享 */
static volatile uint8_t s_suspended;    /* computer asleep (no bus activity for 3 ms) / 电脑已休眠（总线 3 ms 无活动） */
static uint8_t  s_setup[8] __attribute__((aligned(4)));   /* last SETUP packet / 最近一个 SETUP 包 */
static uint8_t  s_ep0_data_sent;        /* EP0 IN data stage in flight: OUT status follows / EP0 IN 数据阶段进行中：随后是 OUT 状态阶段 */

/* Hand-over between the main loop (usb_msc.c) and the interrupt. The main
 * loop writes a buffer address and length with the interrupt masked; the
 * interrupt moves the bytes and sets *_done; the main loop reads and clears
 * *_done. volatile: both sides read them.
 * 主循环（usb_msc.c）与中断之间的交接。主循环在屏蔽中断的情况下
 * 写入缓冲区地址和长度；中断搬运字节并置位 *_done；主循环读取并清除
 * *_done。使用 volatile：双方都会读取这些变量。 */
/* EP1 IN: ISR fills the FIFO from here */
/* EP1 IN：中断服务程序从这里取数据填充 FIFO */
static const uint8_t *volatile s_in_ptr;    /* next byte to push / 下一个要压入的字节 */
static volatile uint32_t s_in_left;         /* bytes not yet in the FIFO / 尚未放入 FIFO 的字节数 */
static volatile uint8_t  s_in_done;         /* transfer complete (all packets acked) / 传输完成（所有包均已被确认） */
/* EP1 OUT: ISR stores packets here */
/* EP1 OUT：中断服务程序把收到的包存到这里 */
static uint8_t *volatile s_out_ptr;         /* destination buffer / 目标缓冲区 */
static volatile uint32_t s_out_cap, s_out_got;  /* buffer size / bytes received (may exceed cap) / 缓冲区大小 / 已收字节数（可能超过 cap） */
static volatile uint8_t  s_out_done, s_out_armed;   /* transfer complete / a buffer is waiting / 传输完成 / 有缓冲区在等待接收 */

/* ------------------------------------------------------------ helpers */
/* ---- 辅助函数 ---- */
/* Busy-wait until bits clear / set, at most 200000 reads (a few ms at
 * 168 MHz). The core answers in microseconds; a timeout means it is stuck
 * (e.g. its clock is off). Then -1 is returned and the caller carries on:
 * a hung USB core must never hang the player.
 * 忙等直到某些位被清除/置位，最多读 200000 次（168 MHz 下为几 ms）。
 * 内核通常在微秒级内响应；超时说明它卡住了（例如其时钟已关闭）。
 * 此时返回 -1，调用者继续执行：USB 内核挂死绝不能让播放器也挂死。 */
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

/* Empty a TX FIFO (data queued for a reply nobody wants any more) or the RX
 * FIFO. RM0090 OTG_FS_GRSTCTL (p. 1265): flush only while the AHB side is
 * idle (AHBIDL), and wait until the core clears the flush bit.
 * 清空一个 TX FIFO（为已无人需要的应答排队的数据）或 RX FIFO。
 * RM0090 OTG_FS_GRSTCTL（p. 1265）：只能在 AHB 侧空闲（AHBIDL）时刷新，
 * 并等待内核清除刷新位。 */
static void flush_tx(uint32_t fifo)     /* fifo = endpoint number; 0x10 = all TX FIFOs / fifo = 端点号；0x10 = 所有 TX FIFO */
{
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_TXFFLSH | (fifo << USB_OTG_GRSTCTL_TXFNUM_Pos);
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_TXFFLSH);
}

static void flush_rx(void)
{
    (void)wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_RXFFLSH;
    (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_RXFFLSH);
}

/* Copy n bytes to an endpoint's TX FIFO, 32 bits at a time. The caller has
 * checked there is room. The last word is padded; the core sends only the
 * byte count programmed in DIEPTSIZ.
 * 把 n 个字节拷贝到某端点的 TX FIFO，每次 32 位。调用者已确认
 * 空间足够。最后一个字会被填充；内核只发送 DIEPTSIZ 中设定的字节数。 */
static void fifo_write(uint32_t ep, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4u) {
        uint32_t w = 0, k = n - i < 4u ? n - i : 4u;
        for (uint32_t j = 0; j < k; j++) w |= (uint32_t)p[i + j] << (8u * j);
        FIFO(ep) = w;
    }
}

/* Pop n bytes from the RX FIFO; keep at most cap of them in p (p may be 0). */
/* 从 RX FIFO 弹出 n 个字节；最多保存 cap 个到 p 中（p 可以为 0）。 */
static void fifo_read(uint8_t *p, uint32_t n, uint32_t cap)
{
    for (uint32_t i = 0; i < n; i += 4u) {
        uint32_t w = FIFO(0);
        for (uint32_t j = 0; j < 4u && i + j < n; j++) {
            if (p && i + j < cap) p[i + j] = (uint8_t)(w >> (8u * j));
        }
    }
}

/* ------------------------------------------------------------ EP0 */
/* A control transfer has 2 or 3 stages (USB 2.0 8.5.3, p. 253 of the USB pdf):
 *   SETUP (8 bytes, computer -> device)
 *   [DATA IN: our reply, e.g. a descriptor]
 *   STATUS: an empty packet in the other direction (OUT after a DATA IN,
 *           IN when there was no data stage)
 * EP0 is always ready for a SETUP: the core accepts one even while the
 * endpoint is NAKing or stalled.
 * 一次控制传输有 2 或 3 个阶段（USB 2.0 8.5.3，USB pdf 第 253 页）：
 *   SETUP（8 字节，电脑 -> 设备）
 *   [DATA IN：我们的应答，例如一个描述符]
 *   STATUS：反方向的一个空包（DATA IN 之后为 OUT，
 *           没有数据阶段时为 IN）
 * EP0 总是准备好接收 SETUP：即使端点正在回 NAK 或处于 STALL，
 * 内核也会接收 SETUP。 */

/* Arm EP0 OUT for SETUP packets (up to 3 back-to-back, RM0090 34.17.5).
 * DOEPTSIZ0 (p. 1310): STUPCNT = 3 SETUPs, PKTCNT = 1, XFRSIZ = 3 x 8 bytes.
 * 让 EP0 OUT 准备接收 SETUP 包（最多连续 3 个，RM0090 34.17.5）。
 * DOEPTSIZ0（p. 1310）：STUPCNT = 3 个 SETUP，PKTCNT = 1，XFRSIZ = 3 x 8 字节。 */
static void ep0_setup_arm(void)
{
    OUTEP(0)->DOEPTSIZ = (3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos) | (1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | (3u * 8u);
}

/* EP0 IN: one packet (every reply is < 64 bytes) or a zero-length status.
 * Program size and packet count (DIEPTSIZ0), enable the endpoint, then push
 * the bytes; the core sends them at the computer's next IN token.
 * If a reply ever grows past 64 bytes, this must send several packets.
 * EP0 IN：一个数据包（每个应答都 < 64 字节）或一个零长度状态包。
 * 设置长度和包数（DIEPTSIZ0），使能端点，然后压入字节；内核会在
 * 电脑发出下一个 IN 令牌时发送它们。
 * 如果将来某个应答超过 64 字节，这里就必须分多个包发送。 */
static void ep0_send(const uint8_t *d, uint32_t len)
{
    INEP(0)->DIEPTSIZ = (1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos) | len;
    INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_CNAK | USB_OTG_DIEPCTL_EPENA;
    if (len) fifo_write(0, d, len);
}

/* After an IN data stage the host sends a zero-length OUT status packet. */
/* 在 IN 数据阶段之后，主机会发送一个零长度的 OUT 状态包。 */
static void ep0_status_out_arm(void)
{
    OUTEP(0)->DOEPTSIZ = (3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos) | (1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | USB_EP0_SIZE;
    OUTEP(0)->DOEPCTL |= USB_OTG_DOEPCTL_CNAK | USB_OTG_DOEPCTL_EPENA;
}

/* Unsupported request: STALL both directions of EP0. */
/* 不支持的请求：对 EP0 的两个方向都回 STALL。 */
static void ep0_stall(void)
{
    /* cleared by the core when the next SETUP arrives */
    /* 下一个 SETUP 到来时由内核自动清除 */
    INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_STALL;
    OUTEP(0)->DOEPCTL |= USB_OTG_DOEPCTL_STALL;
}

/* ------------------------------------------------------------ EP1 (bulk) */
/* ---- EP1（批量端点）---- */
/* Forget any transfer in progress (software side only; registers untouched). */
/* 丢弃正在进行的传输（仅软件侧；不动寄存器）。 */
static void ep1_reset_sw(void)
{
    s_in_left = 0;
    s_in_done = 0;
    s_out_done = 0;
    s_out_armed = 0;
    s_out_got = 0;
    s_std.halt_in = 0;
    s_std.halt_out = 0;
}

/* SET_CONFIGURATION 1: activate EP1 IN and OUT as 64-byte bulk endpoints
 * (RM0090 "Endpoint initialization on SetConfiguration", p. 1342).
 * DIEPCTL1 / DOEPCTL1 fields (p. 1299): MPSIZ = 64, EPTYP = bulk,
 * TXFNUM = 1 (IN uses TX FIFO 1 = DIEPTXF1), SD0PID = start with DATA0,
 * USBAEP = endpoint active, SNAK = answer NAK until a transfer is armed.
 * DAINTMSK (p. 1295): bit n = IN endpoint n, bit 16 + n = OUT endpoint n.
 * SET_CONFIGURATION 1：把 EP1 IN 和 OUT 激活为 64 字节批量端点
 * （RM0090 "Endpoint initialization on SetConfiguration"，p. 1342）。
 * DIEPCTL1 / DOEPCTL1 各字段（p. 1299）：MPSIZ = 64，EPTYP = 批量，
 * TXFNUM = 1（IN 使用 TX FIFO 1 = DIEPTXF1），SD0PID = 从 DATA0 开始，
 * USBAEP = 端点激活，SNAK = 在准备好传输之前一律回 NAK。
 * DAINTMSK（p. 1295）：bit n = IN 端点 n，bit 16 + n = OUT 端点 n。 */
static void ep1_open(void)
{
    INEP(1)->DIEPCTL = USB_BULK_SIZE | (EPTYP_BULK << USB_OTG_DIEPCTL_EPTYP_Pos) | (1u << USB_OTG_DIEPCTL_TXFNUM_Pos) |
                       USB_OTG_DIEPCTL_SD0PID_SEVNFRM | USB_OTG_DIEPCTL_USBAEP | USB_OTG_DIEPCTL_SNAK;
    OUTEP(1)->DOEPCTL = USB_BULK_SIZE | (EPTYP_BULK << USB_OTG_DOEPCTL_EPTYP_Pos) |
                        USB_OTG_DOEPCTL_SD0PID_SEVNFRM | USB_OTG_DOEPCTL_USBAEP | USB_OTG_DOEPCTL_SNAK;
    DEV->DAINTMSK |= (1u << 1) | (1u << 17);
    ep1_reset_sw();
}

/* Disable EP1 OUT the RM0090 way (34.17.6 "disabling an OUT endpoint"):
 * global OUT NAK first, then EPDIS, wait for EPDISD, release the NAK.
 * 按 RM0090 规定的方式禁用 EP1 OUT（34.17.6 "disabling an OUT endpoint"）：
 * 先设全局 OUT NAK，再设 EPDIS，等待 EPDISD，然后解除 NAK。 */
static void ep1_out_disable(void)
{
    if (!(OUTEP(1)->DOEPCTL & USB_OTG_DOEPCTL_EPENA)) return;
    DEV->DCTL |= USB_OTG_DCTL_SGONAK;
    (void)wait_set(&OTG->GINTSTS, USB_OTG_GINTSTS_BOUTNAKEFF);
    OUTEP(1)->DOEPCTL |= USB_OTG_DOEPCTL_SNAK | USB_OTG_DOEPCTL_EPDIS;
    (void)wait_set(&OUTEP(1)->DOEPINT, USB_OTG_DOEPINT_EPDISD);
    OUTEP(1)->DOEPINT = USB_OTG_DOEPINT_EPDISD;
    DEV->DCTL |= USB_OTG_DCTL_CGONAK;
}

/* Disable EP1 IN: NAK, then EPDIS, wait for EPDISD; the caller flushes. */
/* 禁用 EP1 IN：先 NAK，再 EPDIS，等待 EPDISD；由调用者负责刷新 FIFO。 */
static void ep1_in_disable(void)
{
    if (!(INEP(1)->DIEPCTL & USB_OTG_DIEPCTL_EPENA)) return;
    INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_SNAK;
    INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_EPDIS;
    (void)wait_set(&INEP(1)->DIEPINT, USB_OTG_DIEPINT_EPDISD);
    INEP(1)->DIEPINT = USB_OTG_DIEPINT_EPDISD;
}

/* SET_CONFIGURATION 0, bus reset or power-down: stop both EP1 directions,
 * mask their interrupts, drop queued IN data.
 * SET_CONFIGURATION 0、总线复位或断电时：停止 EP1 的两个方向，
 * 屏蔽其中断，丢弃排队中的 IN 数据。 */
static void ep1_close(void)
{
    DEV->DAINTMSK &= ~((1u << 1) | (1u << 17));
    DEV->DIEPEMPMSK &= ~(1u << 1);
    ep1_in_disable();
    INEP(1)->DIEPCTL &= ~USB_OTG_DIEPCTL_USBAEP;
    ep1_out_disable();
    OUTEP(1)->DOEPCTL &= ~USB_OTG_DOEPCTL_USBAEP;
    INEP(1)->DIEPINT = EPINT_ALL;
    OUTEP(1)->DOEPINT = EPINT_ALL;
    flush_tx(1);
    ep1_reset_sw();
}

/* Fill EP1's TX FIFO with as many whole packets as fit (ISR, and once from
 * usbd_in_start with the interrupt masked). DTXFSTS1.INEPTFSAV (p. 1312) is
 * the free space in 32-bit words. When the FIFO is full we return; the TXFE
 * interrupt (FIFO half empty, GAHBCFG.TXFELVL = 0) calls us again.
 * 用尽可能多的完整数据包填充 EP1 的 TX FIFO（在中断服务程序中调用，
 * 也会在 usbd_in_start 中屏蔽中断时调用一次）。DTXFSTS1.INEPTFSAV（p. 1312）
 * 是以 32 位字计的剩余空间。FIFO 满时返回；TXFE 中断（FIFO 半空，
 * GAHBCFG.TXFELVL = 0）会再次调用本函数。 */
static void ep1_fill(void)
{
    while (s_in_left) {
        uint32_t n = s_in_left > USB_BULK_SIZE ? USB_BULK_SIZE : s_in_left;
        if ((INEP(1)->DTXFSTS & USB_OTG_DTXFSTS_INEPTFSAV) < (n + 3u) / 4u) return;   /* full: wait for TXFE / 已满：等待 TXFE */
        fifo_write(1, s_in_ptr, n);
        s_in_ptr += n;
        s_in_left -= n;
    }
    DEV->DIEPEMPMSK &= ~(1u << 1);                  /* everything is in the FIFO / 全部数据已放入 FIFO */
}

/* Start an IN transfer of len bytes on EP1 (len 0 = one empty packet).
 * PKTCNT = number of packets the core will send; the last one is short
 * unless len is a multiple of 64. The interrupt is masked while we set up,
 * because the ISR also calls ep1_fill() and reads s_in_*.
 * 在 EP1 上启动一次 len 字节的 IN 传输（len 为 0 = 一个空包）。
 * PKTCNT = 内核要发送的包数；除非 len 是 64 的倍数，否则最后一个包
 * 是短包。配置期间屏蔽中断，因为中断服务程序也会调用 ep1_fill()
 * 并读取 s_in_*。 */
void usbd_in_start(const uint8_t *buf, uint32_t len)
{
    uint32_t pk = len ? (len + USB_BULK_SIZE - 1u) / USB_BULK_SIZE : 1u;
    NVIC_DisableIRQ(OTG_FS_IRQn);
    s_in_ptr = buf;
    s_in_left = len;
    s_in_done = 0;
    INEP(1)->DIEPTSIZ = (pk << USB_OTG_DIEPTSIZ_PKTCNT_Pos) | len;
    INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_CNAK | USB_OTG_DIEPCTL_EPENA;
    if (len) {
        DEV->DIEPEMPMSK |= 1u << 1;
        ep1_fill();                                 /* first 512 B now, the rest from TXFE / 现在先放 512 B，其余由 TXFE 中断补充 */
    }
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

/* Main loop: 1 once after the IN transfer completed (then cleared). */
/* 主循环调用：IN 传输完成后返回一次 1（随后清除）。 */
int usbd_in_done(void)
{
    if (!s_in_done) return 0;
    s_in_done = 0;
    return 1;
}

/* Receive into buf. If EP1 OUT is still armed (a transfer cut short by a
 * reset recovery), only the destination changes: the next CBW is a short
 * packet (31 bytes) and ends that transfer anyway.
 * 接收数据到 buf。如果 EP1 OUT 仍处于就绪状态（某次传输因复位恢复
 * 而中断），则只更换目标缓冲区：下一个 CBW 是短包（31 字节），
 * 无论如何都会结束那次传输。 */
void usbd_out_start(uint8_t *buf, uint32_t len)
{
    uint32_t pk = (len + USB_BULK_SIZE - 1u) / USB_BULK_SIZE;
    if (!pk) pk = 1;
    NVIC_DisableIRQ(OTG_FS_IRQn);
    s_out_ptr = buf;
    s_out_cap = len;
    s_out_got = 0;
    s_out_done = 0;
    if (!(OUTEP(1)->DOEPCTL & USB_OTG_DOEPCTL_EPENA)) {
        OUTEP(1)->DOEPTSIZ = (pk << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | (pk * USB_BULK_SIZE);
        OUTEP(1)->DOEPCTL |= USB_OTG_DOEPCTL_CNAK | USB_OTG_DOEPCTL_EPENA;
    }
    s_out_armed = 1;
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

/* Main loop: 1 once after the OUT transfer completed; *got = bytes the
 * computer sent (can be more than the buffer: usb_msc.c checks it).
 * 主循环调用：OUT 传输完成后返回一次 1；*got = 电脑发送的字节数
 * （可能超过缓冲区大小：由 usb_msc.c 检查）。 */
int usbd_out_done(uint32_t *got)
{
    if (!s_out_done) return 0;
    s_out_done = 0;
    *got = s_out_got;
    return 1;
}

/* Main loop and ISR (SET_FEATURE) both stall; the ISR clears (CLEAR_FEATURE):
 * mask the interrupt so register and flag change together.
 * 主循环和中断服务程序（SET_FEATURE）都会设置 STALL；中断服务程序负责清除
 * （CLEAR_FEATURE）：屏蔽中断，使寄存器和标志同时改变。 */
void usbd_stall(uint8_t ep)
{
    NVIC_DisableIRQ(OTG_FS_IRQn);
    if (ep & 0x80u) { INEP(1)->DIEPCTL |= USB_OTG_DIEPCTL_STALL; s_std.halt_in = 1; }
    else            { OUTEP(1)->DOEPCTL |= USB_OTG_DOEPCTL_STALL; s_std.halt_out = 1; }
    if (s_phase == PH_ON) NVIC_EnableIRQ(OTG_FS_IRQn);
}

int usbd_halted(uint8_t ep)
{
    /* the ISR clears these: read through a volatile view */
    /* 中断服务程序会清除这些标志：通过 volatile 视图读取 */
    const volatile usb_std_state_t *st = &s_std;
    return ep & 0x80u ? st->halt_in : st->halt_out;
}

/* CLEAR_FEATURE(ENDPOINT_HALT) from the computer, already allowed by
 * msc_on_clear_halt().
 * 来自电脑的 CLEAR_FEATURE(ENDPOINT_HALT)，已经由
 * msc_on_clear_halt() 允许。 */
static void ep1_clear_stall(uint8_t ep)
{
    /* clearing a halt also resets the data toggle to DATA0 (USB 2.0 9.4.5) */
    /* 清除 halt 同时会把数据翻转位复位为 DATA0（USB 2.0 9.4.5） */
    if (ep & 0x80u) {
        INEP(1)->DIEPCTL = (INEP(1)->DIEPCTL & ~USB_OTG_DIEPCTL_STALL) | USB_OTG_DIEPCTL_SD0PID_SEVNFRM;
        s_std.halt_in = 0;
    } else {
        OUTEP(1)->DOEPCTL = (OUTEP(1)->DOEPCTL & ~USB_OTG_DOEPCTL_STALL) | USB_OTG_DOEPCTL_SD0PID_SEVNFRM;
        s_std.halt_out = 0;
    }
}

/* Mass storage reset: drop the IN data in flight. EP1 OUT may stay armed
 * (see usbd_out_start).
 * 大容量存储复位：丢弃正在传输的 IN 数据。EP1 OUT 可以保持就绪
 * （见 usbd_out_start）。 */
void usbd_abort(void)
{
    NVIC_DisableIRQ(OTG_FS_IRQn);
    DEV->DIEPEMPMSK &= ~(1u << 1);
    ep1_in_disable();
    INEP(1)->DIEPINT = USB_OTG_DIEPINT_XFRC;        /* no late "done" for the dropped data / 被丢弃的数据不会再迟到地报告“完成” */
    flush_tx(1);
    s_in_left = 0;
    s_in_done = 0;
    s_out_done = 0;
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

/* ------------------------------------------------------------ interrupt */
/* ---- 中断 ---- */
/* A SETUP packet arrived on EP0 (DOEPINT0.STUP). usb_std_setup() (portable,
 * unit-tested) decides the answer; here it is carried out on the registers:
 *   1. register side effects (address, open / close EP1, clear / set halt)
 *   2. then the reply: STALL, DATA IN (+ OUT status later), or IN status.
 * EP0 上收到了一个 SETUP 包（DOEPINT0.STUP）。由 usb_std_setup()（可移植、
 * 有单元测试）决定如何应答；这里在寄存器上执行：
 *   1. 寄存器副作用（地址、打开/关闭 EP1、清除/设置 halt）
 *   2. 然后应答：STALL、DATA IN（之后是 OUT 状态阶段）或 IN 状态包。 */
static void handle_setup(void)
{
    usb_ctrl_t c;
    /* A new SETUP while an old EP0 reply is still queued (the host gave up
     * on it): drop it, or the next reply would overflow the 64-byte FIFO.
     * 新的 SETUP 到来时旧的 EP0 应答仍在排队（主机已放弃它）：
     * 丢弃它，否则下一个应答会使 64 字节的 FIFO 溢出。 */
    if (INEP(0)->DIEPCTL & USB_OTG_DIEPCTL_EPENA) {
        INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_SNAK;
        INEP(0)->DIEPCTL |= USB_OTG_DIEPCTL_EPDIS;
        (void)wait_set(&INEP(0)->DIEPINT, USB_OTG_DIEPINT_EPDISD);
        INEP(0)->DIEPINT = USB_OTG_DIEPINT_EPDISD;
        flush_tx(0);
    }
    s_ep0_data_sent = 0;
    usb_std_setup(s_setup, &s_std, &c);

    switch (c.action) {
    case USBA_SET_ADDRESS:                          /* OTG core: before the status stage / OTG 内核：在状态阶段之前设置 */
        DEV->DCFG = (DEV->DCFG & ~USB_OTG_DCFG_DAD) | ((uint32_t)c.arg << USB_OTG_DCFG_DAD_Pos);
        break;
    case USBA_SET_CONFIG:
        if (c.arg) ep1_open(); else ep1_close();
        s_std.config = c.arg;
        msc_reset();
        break;
    case USBA_CLEAR_HALT:
        if (msc_on_clear_halt(c.arg)) ep1_clear_stall(c.arg);   /* else: stay stalled (BOT 6.6.1) / 否则：保持 STALL（BOT 6.6.1） */
        break;
    case USBA_SET_HALT:
        usbd_stall(c.arg);
        break;
    case USBA_MSC_RESET:
        msc_reset();
        break;
    default:
        break;
    }

    if (c.kind == USBC_STALL) { ep0_stall(); ep0_setup_arm(); return; }
    ep0_send(c.data, c.kind == USBC_DATA_IN ? c.len : 0u);
    s_ep0_data_sent = c.kind == USBC_DATA_IN;
    if (!s_ep0_data_sent) ep0_setup_arm();
}

/* RXFLVL: the RX FIFO holds at least one entry. Pop the status word
 * (GRXSTSP, p. 1275): endpoint, byte count, packet type; then pop exactly
 * that many bytes, or the FIFO gets out of step. SETUP bytes go to
 * s_setup, EP1 OUT bytes to the buffer of usbd_out_start(). (RM0090 34.17.6
 * "Packet read from FIFO", p. 1343.)
 * RXFLVL：RX FIFO 中至少有一个条目。弹出状态字（GRXSTSP，p. 1275）：
 * 端点、字节数、包类型；然后恰好弹出这么多字节，否则 FIFO 会错位。
 * SETUP 字节存入 s_setup，EP1 OUT 字节存入 usbd_out_start() 提供的缓冲区。
 * （RM0090 34.17.6 "Packet read from FIFO"，p. 1343。） */
static void rx_fifo_level(void)
{
    uint32_t st = OTG->GRXSTSP;                     /* pop the status entry / 弹出状态条目 */
    uint32_t ep = st & USB_OTG_GRXSTSP_EPNUM;
    uint32_t n = (st & USB_OTG_GRXSTSP_BCNT) >> USB_OTG_GRXSTSP_BCNT_Pos;
    uint32_t pkt = (st & USB_OTG_GRXSTSP_PKTSTS) >> USB_OTG_GRXSTSP_PKTSTS_Pos;

    if (pkt == PKT_SETUP_DATA) {
        fifo_read(s_setup, n, sizeof s_setup);
    } else if (pkt == PKT_OUT_DATA && n) {
        if (ep == 1u && s_out_armed) {
            uint32_t got = s_out_got;
            fifo_read(s_out_ptr + got, n, got < s_out_cap ? s_out_cap - got : 0u);
            s_out_got = got + n;                    /* counts extra bytes too: msc checks the size / 多出的字节也计入：由 msc 检查长度 */
        } else {
            fifo_read(0, n, 0);                     /* EP0 OUT data: none is ever expected / EP0 OUT 数据：从不期望收到 */
        }
    }
    /* other entries (OUT transfer complete, SETUP complete, global NAK) carry no data */
    /* 其他条目（OUT 传输完成、SETUP 完成、全局 NAK）不携带数据 */
}

/* OEPINT: an OUT endpoint has an event. DAINT bits 16 + n say which
 * endpoint; its DOEPINT says what: XFRC = transfer complete, STUP = SETUP
 * stage done (the 8 bytes are already in s_setup).
 * OEPINT：某个 OUT 端点有事件。DAINT 的 bit 16 + n 指明是哪个端点；
 * 其 DOEPINT 指明是什么事件：XFRC = 传输完成，STUP = SETUP 阶段完成
 * （8 个字节已在 s_setup 中）。 */
static void out_ep_irq(void)
{
    uint32_t eps = (DEV->DAINT & DEV->DAINTMSK) >> 16;
    if (eps & 1u) {
        uint32_t f = OUTEP(0)->DOEPINT & DEV->DOEPMSK;
        OUTEP(0)->DOEPINT = f;
        if (f & USB_OTG_DOEPINT_XFRC) ep0_setup_arm();      /* OUT status stage done / OUT 状态阶段完成 */
        if (f & USB_OTG_DOEPINT_STUP) handle_setup();
    }
    if (eps & 2u) {
        uint32_t f = OUTEP(1)->DOEPINT & DEV->DOEPMSK;
        OUTEP(1)->DOEPINT = f;
        if ((f & USB_OTG_DOEPINT_XFRC) && s_out_armed) {
            s_out_armed = 0;
            s_out_done = 1;
        }
    }
}

/* IEPINT: an IN endpoint has an event. DAINT bit n = endpoint n.
 *   EP0 XFRC: our reply was sent -> arm the OUT status stage
 *   EP1 XFRC: whole IN transfer sent and acknowledged -> usbd_in_done()
 *   EP1 TXFE: FIFO half empty -> push the next packets (only while
 *             DIEPEMPMSK bit 1 is set, i.e. data is still waiting)
 * IEPINT：某个 IN 端点有事件。DAINT bit n = 端点 n。
 *   EP0 XFRC：我们的应答已发出 -> 准备 OUT 状态阶段
 *   EP1 XFRC：整个 IN 传输已发出并被确认 -> usbd_in_done()
 *   EP1 TXFE：FIFO 半空 -> 压入后续数据包（仅当 DIEPEMPMSK bit 1
 *             置位时，即仍有数据等待发送） */
static void in_ep_irq(void)
{
    uint32_t eps = DEV->DAINT & DEV->DAINTMSK & 0xFFFFu;
    if (eps & 1u) {
        uint32_t f = INEP(0)->DIEPINT & DEV->DIEPMSK;
        INEP(0)->DIEPINT = f;
        if ((f & USB_OTG_DIEPINT_XFRC) && s_ep0_data_sent) {
            s_ep0_data_sent = 0;
            ep0_status_out_arm();
        }
    }
    if (eps & 2u) {
        uint32_t msk = DEV->DIEPMSK | ((DEV->DIEPEMPMSK & 2u) ? USB_OTG_DIEPINT_TXFE : 0u);
        uint32_t f = INEP(1)->DIEPINT & msk;
        if (f & USB_OTG_DIEPINT_XFRC) {
            INEP(1)->DIEPINT = USB_OTG_DIEPINT_XFRC;
            DEV->DIEPEMPMSK &= ~(1u << 1);
            s_in_left = 0;
            s_in_done = 1;
        }
        if (f & USB_OTG_DIEPINT_TXFE) ep1_fill();     /* TXFE is a status bit, not cleared by writing / TXFE 是状态位，不能通过写操作清除 */
    }
}

/* USBRST: the computer reset the bus (after attach, and on errors). Back to
 * address 0, unconfigured, only EP0 ready for SETUP. RM0090 34.17.5
 * "Endpoint initialization on USB reset" (p. 1341): NAK all OUT endpoints,
 * unmask EP0 interrupts, arm EP0 for 3 SETUPs. Also resets the BOT state.
 * USBRST：电脑复位了总线（连接后以及出错时）。回到地址 0、
 * 未配置状态，只有 EP0 准备接收 SETUP。RM0090 34.17.5
 * "Endpoint initialization on USB reset"（p. 1341）：所有 OUT 端点回 NAK，
 * 解除 EP0 中断屏蔽，让 EP0 准备接收 3 个 SETUP。同时复位 BOT 状态。 */
static void bus_reset(void)
{
    DEV->DCTL &= ~USB_OTG_DCTL_RWUSIG;
    flush_tx(0x10u);
    for (uint32_t i = 0; i < N_EPS; i++) {
        INEP(i)->DIEPINT = EPINT_ALL;
        INEP(i)->DIEPCTL &= ~USB_OTG_DIEPCTL_STALL;
        OUTEP(i)->DOEPINT = EPINT_ALL;
        OUTEP(i)->DOEPCTL &= ~USB_OTG_DOEPCTL_STALL;
        OUTEP(i)->DOEPCTL |= USB_OTG_DOEPCTL_SNAK;
    }
    ep1_close();
    DEV->DAINTMSK = (1u << 0) | (1u << 16);         /* EP0 IN + OUT */
    DEV->DOEPMSK = USB_OTG_DOEPMSK_STUPM | USB_OTG_DOEPMSK_XFRCM;
    DEV->DIEPMSK = USB_OTG_DIEPMSK_XFRCM;
    DEV->DIEPEMPMSK = 0;
    DEV->DCFG &= ~USB_OTG_DCFG_DAD;                 /* address 0 / 地址 0 */
    ep0_setup_arm();
    s_std.config = 0;
    s_ep0_data_sent = 0;
    s_suspended = 0;
    msc_reset();
}

/* The one OTG_FS interrupt (vector OTG_FS_IRQn, priority 6). GINTSTS holds
 * the global flags (p. 1267); only unmasked ones are handled. The RX FIFO is
 * drained first so a SETUP is read before its STUP event is processed. Each
 * call is short (at most 16 FIFO entries, a few 64-byte copies), so it never
 * delays audio.
 * 唯一的 OTG_FS 中断（向量 OTG_FS_IRQn，优先级 6）。GINTSTS 保存
 * 全局标志（p. 1267）；只处理未被屏蔽的标志。先排空 RX FIFO，
 * 这样在处理 STUP 事件之前就已读取了对应的 SETUP。每次调用都很短
 * （最多 16 个 FIFO 条目、几次 64 字节拷贝），因此不会延误音频。 */
void OTG_FS_IRQHandler(void)
{
    uint32_t st = OTG->GINTSTS & OTG->GINTMSK;

    if (st & USB_OTG_GINTSTS_RXFLVL) {
        OTG->GINTMSK &= ~USB_OTG_GINTMSK_RXFLVLM;  /* RM0090: mask while popping / RM0090：弹出期间屏蔽 */
        for (int i = 0; i < 16 && (OTG->GINTSTS & USB_OTG_GINTSTS_RXFLVL); i++) rx_fifo_level();
        OTG->GINTMSK |= USB_OTG_GINTMSK_RXFLVLM;
    }
    if (st & USB_OTG_GINTSTS_OEPINT) out_ep_irq();
    if (st & USB_OTG_GINTSTS_IEPINT) in_ep_irq();
    if (st & USB_OTG_GINTSTS_USBRST) {
        OTG->GINTSTS = USB_OTG_GINTSTS_USBRST;
        bus_reset();
    }
    if (st & USB_OTG_GINTSTS_ENUMDNE) {
        OTG->GINTSTS = USB_OTG_GINTSTS_ENUMDNE;
        INEP(0)->DIEPCTL &= ~USB_OTG_DIEPCTL_MPSIZ; /* MPSIZ 0 = 64-byte EP0 / MPSIZ 0 = 64 字节的 EP0 */
        DEV->DCTL |= USB_OTG_DCTL_CGINAK;
    }
    if (st & USB_OTG_GINTSTS_USBSUSP) {
        OTG->GINTSTS = USB_OTG_GINTSTS_USBSUSP;
        s_suspended = 1;
    }
    if (st & USB_OTG_GINTSTS_WKUINT) {
        OTG->GINTSTS = USB_OTG_GINTSTS_WKUINT;
        s_suspended = 0;
    }
}

/* ------------------------------------------------------------ power up/down */
/* ---- 上电/断电 ---- */
/* Stage 1: clock, pins, core reset, force device mode. The core needs 25 ms
 * after FDMOD before it may be programmed (RM0090 OTG_FS_GUSBCFG, p. 1263),
 * so the rest runs from usb_poll() later instead of blocking the audio loop.
 * Order follows RM0090 34.17.1 "Core initialization" (p. 1323).
 * TRDT = 6: USB turnaround time for an AHB clock >= 32 MHz (table 204, p. 1264;
 * ours is 168 MHz).
 * 第 1 阶段：时钟、引脚、内核复位、强制设备模式。设置 FDMOD 后内核需要
 * 25 ms 才能被配置（RM0090 OTG_FS_GUSBCFG，p. 1263），因此其余步骤
 * 稍后由 usb_poll() 执行，而不是阻塞音频循环。
 * 顺序遵循 RM0090 34.17.1 "Core initialization"（p. 1323）。
 * TRDT = 6：AHB 时钟 >= 32 MHz 时的 USB 周转时间（table 204，p. 1264；
 * 我们的是 168 MHz）。 */
static void core_start(void)
{
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
    RCC->AHB2RSTR |= RCC_AHB2RSTR_OTGFSRST;         /* whole peripheral back to reset state / 整个外设回到复位状态 */
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_OTGFSRST;
    gpio_af(PIN_USB_DM, 10u, GPIO_SPEED_HIGH);
    gpio_af(PIN_USB_DP, 10u, GPIO_SPEED_HIGH);

    OTG->GAHBCFG &= ~USB_OTG_GAHBCFG_GINT;
    OTG->GUSBCFG |= USB_OTG_GUSBCFG_PHYSEL;         /* embedded full-speed PHY / 内置全速 PHY */
    if (wait_set(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL) == 0) {
        OTG->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;      /* core soft reset / 内核软复位 */
        (void)wait_clear(&OTG->GRSTCTL, USB_OTG_GRSTCTL_CSRST);
    }
    DEV->DCTL |= USB_OTG_DCTL_SDIS;                 /* pull-up stays off until core_init() is done / core_init() 完成前上拉保持关闭 */
    /* transceiver on; VBUS sensing off (we read VBUS on a GPIO, PA9 stays free) */
    /* 打开收发器；关闭 VBUS 检测（我们通过 GPIO 读取 VBUS，PA9 保持空闲） */
    OTG->GCCFG = USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS;
    /* device mode; turnaround time 6 for an AHB clock >= 32 MHz (ST reference value) */
    /* 设备模式；AHB 时钟 >= 32 MHz 时周转时间为 6（ST 参考值） */
    OTG->GUSBCFG = (OTG->GUSBCFG & ~(USB_OTG_GUSBCFG_FHMOD | USB_OTG_GUSBCFG_TRDT)) |
                   USB_OTG_GUSBCFG_FDMOD | (6u << USB_OTG_GUSBCFG_TRDT_Pos);
    s_t_mode = millis();
    s_phase = PH_MODE_WAIT;
}

/* Stage 2: device registers, FIFOs, interrupts, then the D+ pull-up.
 * RM0090 34.17.3 "Device initialization" (p. 1324): DCFG speed, interrupt
 * masks; FIFO sizes per 34.13.1 (p. 1249). Clearing DCTL.SDIS (p. 1291) is
 * last: it switches on the internal 1.5 k pull-up on D+, which is how a
 * full-speed device tells the computer "I am here" (USB 2.0 7.1.7.3).
 * 第 2 阶段：设备寄存器、FIFO、中断，最后是 D+ 上拉。
 * RM0090 34.17.3 "Device initialization"（p. 1324）：DCFG 速度、中断屏蔽；
 * FIFO 大小按 34.13.1（p. 1249）。最后清除 DCTL.SDIS（p. 1291）：
 * 它打开 D+ 上的内部 1.5 k 上拉，全速设备就是靠这个告诉电脑
 * “我在这里”（USB 2.0 7.1.7.3）。 */
static void core_init(void)
{
    PCGCCTL = 0;                                    /* PHY clock running / PHY 时钟运行 */
    DEV->DCTL |= USB_OTG_DCTL_SDIS;                 /* stay invisible while we set up / 配置期间对电脑保持不可见 */
    DEV->DCFG = (DEV->DCFG & ~(USB_OTG_DCFG_DSPD | USB_OTG_DCFG_DAD | USB_OTG_DCFG_PFIVL)) | USB_OTG_DCFG_DSPD;   /* 3 = full speed / 3 = 全速 */

    OTG->GRXFSIZ = RX_WORDS;
    OTG->DIEPTXF0_HNPTXFSIZ = (EP0_WORDS << 16) | RX_WORDS;
    OTG->DIEPTXF[0] = (EP1_WORDS << 16) | (RX_WORDS + EP0_WORDS);   /* DIEPTXF1 = EP1's FIFO / DIEPTXF1 = EP1 的 FIFO */
    flush_tx(0x10u);
    flush_rx();

    DEV->DIEPMSK = 0;
    DEV->DOEPMSK = 0;
    DEV->DAINTMSK = 0;
    DEV->DIEPEMPMSK = 0;
    for (uint32_t i = 0; i < N_EPS; i++) {
        INEP(i)->DIEPCTL = (INEP(i)->DIEPCTL & USB_OTG_DIEPCTL_EPENA) ? USB_OTG_DIEPCTL_EPDIS | USB_OTG_DIEPCTL_SNAK : 0u;
        INEP(i)->DIEPTSIZ = 0;
        INEP(i)->DIEPINT = EPINT_ALL;
        OUTEP(i)->DOEPCTL = (OUTEP(i)->DOEPCTL & USB_OTG_DOEPCTL_EPENA) ? USB_OTG_DOEPCTL_EPDIS | USB_OTG_DOEPCTL_SNAK : 0u;
        OUTEP(i)->DOEPTSIZ = 0;
        OUTEP(i)->DOEPINT = EPINT_ALL;
    }

    s_std.config = 0;
    ep1_reset_sw();
    s_ep0_data_sent = 0;
    s_suspended = 0;

    OTG->GINTSTS = 0xBFFFFFFFu;                     /* clear everything pending / 清除所有挂起标志 */
    OTG->GINTMSK = USB_OTG_GINTMSK_USBRST | USB_OTG_GINTMSK_ENUMDNEM | USB_OTG_GINTMSK_RXFLVLM |
                   USB_OTG_GINTMSK_IEPINT | USB_OTG_GINTMSK_OEPINT | USB_OTG_GINTMSK_USBSUSPM | USB_OTG_GINTMSK_WUIM;
    OTG->GAHBCFG |= USB_OTG_GAHBCFG_GINT;           /* TXFELVL = 0: TXFE when half empty / TXFELVL = 0：半空时触发 TXFE */
    NVIC_SetPriority(OTG_FS_IRQn, IRQ_PRIO);
    NVIC_EnableIRQ(OTG_FS_IRQn);

    DEV->DCTL &= ~USB_OTG_DCTL_SDIS;                /* D+ pull-up on: the computer sees us / 打开 D+ 上拉：电脑能看到我们了 */
    s_phase = PH_ON;
    LOGI("usb", "connected (pull-up on)");
}

static void core_stop(void)
{
    if (s_phase == PH_OFF) return;
    NVIC_DisableIRQ(OTG_FS_IRQn);
    DEV->DCTL |= USB_OTG_DCTL_SDIS;                 /* pull-up off: the drive vanishes / 关闭上拉：U盘从电脑上消失 */
    OTG->GAHBCFG &= ~USB_OTG_GAHBCFG_GINT;
    OTG->GCCFG = 0;                                 /* transceiver off / 关闭收发器 */
    RCC->AHB2ENR &= ~RCC_AHB2ENR_OTGFSEN;
    gpio_in(PIN_USB_DM, 0);
    gpio_in(PIN_USB_DP, 0);
    s_std.config = 0;
    ep1_reset_sw();
    s_suspended = 0;
    s_phase = PH_OFF;
    msc_reset();
    LOGI("usb", "disconnected");
}

/* ------------------------------------------------------------ public */
/* ---- 公共接口 ---- */
/* Once at start-up: serial number from the chip's 96-bit unique ID (at
 * 0x1FFF7A10; BOT 4.1.1 wants at least 12 hex digits, we give 24), pins as
 * inputs. The core itself stays off until a cable appears (usb_poll).
 * 启动时调用一次：用芯片的 96 位唯一 ID（位于 0x1FFF7A10；BOT 4.1.1
 * 要求至少 12 位十六进制数字，我们给出 24 位）生成序列号，引脚设为
 * 输入。内核本身保持关闭，直到检测到线缆插入（usb_poll）。 */
void usb_init(void)
{
    char sn[25];
    static const char hex[] = "0123456789ABCDEF";
    const uint32_t *uid = (const uint32_t *)UID_BASE;   /* 96-bit unique ID: our serial number / 96 位唯一 ID：作为我们的序列号 */
    for (int w = 0; w < 3; w++)
        for (int i = 0; i < 8; i++) sn[w * 8 + i] = hex[(uid[w] >> (28 - 4 * i)) & 0xFu];
    sn[24] = 0;
    usb_std_init(sn);

    gpio_in(PIN_USB_VBUS, USB_VBUS_PULL);           /* board.h: pull-down on DISC1, none on the PCB divider / board.h：DISC1 上用下拉，PCB 分压电路上不用 */
    gpio_in(PIN_USB_DM, 0);
    gpio_in(PIN_USB_DP, 0);
}

void usb_enable(int on) { s_enabled = (uint8_t)(on != 0); }

/* Before STOP mode / power off: everything off now, and stay off. */
/* 进入 STOP 模式/关机前：立即全部关闭，并保持关闭。 */
void usb_shutdown(void)
{
    s_enabled = 0;
    core_stop();
}

int usb_vbus(void)       { return s_vbus; }
int usb_connected(void)  { return s_phase == PH_ON; }
int usb_configured(void) { return s_phase == PH_ON && s_std.config; }
int usb_suspended(void)  { return s_suspended; }

/* Main loop, every pass. Debounce VBUS, step the power-up stages, and once
 * the computer has configured us, run the mass-storage state machine (a few
 * steps per pass so the player keeps its timing; each SD access ~1-2 ms).
 * 主循环每次都调用。对 VBUS 消抖，推进上电阶段；一旦电脑完成了
 * 配置，就运行大容量存储状态机（每次只走几步，以保证播放器的
 * 时序；每次 SD 访问约 1-2 ms）。 */
void usb_poll(void)
{
    /* VBUS debounce: 50 ms stable (a cable bounces while it slides in) */
    /* VBUS 消抖：稳定 50 ms（线缆插入过程中会抖动） */
    uint32_t now = millis();
    uint8_t raw = (uint8_t)gpio_read(PIN_USB_VBUS);
    if (raw != s_vbus_raw) { s_vbus_raw = raw; s_vbus_t = now; }
    else if (raw != s_vbus && now - s_vbus_t >= 50u) s_vbus = raw;

    int want = s_vbus && s_enabled;
    if (!want) { core_stop(); return; }
    if (s_phase == PH_OFF) core_start();
    if (s_phase == PH_MODE_WAIT) {
        if (now - s_t_mode < 30u) return;
        core_init();
    }
    if (!s_std.config) return;
    /* mass storage: a few steps per call (each SD access is ~1-2 ms) */
    /* 大容量存储：每次调用走几步（每次 SD 访问约 1-2 ms） */
    for (int i = 0; i < 8 && msc_poll(); i++) { }
}
