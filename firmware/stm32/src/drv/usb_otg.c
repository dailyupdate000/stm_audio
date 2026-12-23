/* usb_otg.c -- see usb_otg.h
 * usb_otg.c —— 参见 usb_otg.h
 *
 * The OTG_FS core in device mode (RM0090 chapter 34 "USB on-the-go
 * full-speed", 34.17 programming model), driven through the STM32Cube HAL
 * PCD driver (stm32f4xx_hal_pcd.c, stm32f4xx_hal_pcd_ex.c, and the core
 * layer stm32f4xx_ll_usb.c below it). No DMA (the F4's OTG_FS has none):
 * the HAL's interrupt handler copies packets between the core's 1.25 KB
 * FIFO RAM and our buffers.
 * OTG_FS 内核的设备模式（RM0090 第 34 章 "USB on-the-go full-speed"，
 * 34.17 节编程模型），通过 STM32Cube HAL 的 PCD 驱动（stm32f4xx_hal_pcd.c、
 * stm32f4xx_hal_pcd_ex.c，以及其下层 stm32f4xx_ll_usb.c）驱动。不使用 DMA
 * （F4 的 OTG_FS 没有 DMA）：由 HAL 的中断处理函数在内核的 1.25 KB FIFO RAM
 * 与我们的缓冲区之间拷贝数据包。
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
 * FIFO RAM (320 words of 4 bytes), set up in core_init() with
 * HAL_PCDEx_SetRxFiFo / HAL_PCDEx_SetTxFiFo:
 *     RX (all OUT endpoints + SETUP) 128 words   512 B = 8 packets
 *     EP0 TX                          16 words    64 B = 1 packet
 *     EP1 TX                         128 words   512 B = 8 packets
 * FIFO RAM（320 个 4 字节字），在 core_init() 中用 HAL_PCDEx_SetRxFiFo /
 * HAL_PCDEx_SetTxFiFo 划分（见上表：RX 供所有 OUT 端点和 SETUP 共用，
 * EP0 TX 可容纳 1 个包，EP1 TX 可容纳 8 个包）。
 *
 * Who does what:
 *   OTG_FS_IRQHandler (priority 6, below audio DMA 1/2 and Bluetooth UART 5)
 *     -> HAL_PCD_IRQHandler, which calls back into this file:
 *     - HAL_PCD_ResetCallback (after a bus reset): EP0 open, EP1 closed
 *     - HAL_PCD_SetupStageCallback: usb_std_setup() -> reply / stall (< 64 B)
 *     - HAL_PCD_DataOutStageCallback(EP1): the buffer given by
 *       usbd_out_start() is full or a short packet came -> usbd_out_done()
 *     - HAL_PCD_DataInStageCallback(EP0): reply sent -> arm the OUT status
 *       stage; (EP1): whole IN transfer acknowledged -> usbd_in_done()
 *     - Suspend / Resume callbacks
 *     The HAL itself refills EP1's TX FIFO whenever it is half empty.
 *   main loop: usb_poll() -> msc_poll() (SCSI commands and SD card access)
 * So enumeration keeps working while the main loop is busy (e.g. 300 ms of
 * practice analysis), and the slow SD access never runs inside an interrupt.
 * 分工：
 *   OTG_FS_IRQHandler（优先级 6，低于音频 DMA 1/2 和蓝牙 UART 5）
 *     -> HAL_PCD_IRQHandler，它再回调本文件中的函数：
 *     - HAL_PCD_ResetCallback（总线复位之后）：打开 EP0，关闭 EP1
 *     - HAL_PCD_SetupStageCallback：usb_std_setup() -> 应答/STALL（< 64 B）
 *     - HAL_PCD_DataOutStageCallback(EP1)：usbd_out_start() 提供的缓冲区
 *       已满或收到短包 -> usbd_out_done()
 *     - HAL_PCD_DataInStageCallback(EP0)：应答已发出 -> 准备 OUT 状态阶段；
 *       (EP1)：整个 IN 传输已被确认 -> usbd_in_done()
 *     - 挂起 / 唤醒回调
 *     EP1 的 TX FIFO 每次半空时由 HAL 自己补充数据。
 *   主循环：usb_poll() -> msc_poll()（SCSI 命令和 SD 卡访问）
 * 因此即使主循环正忙（例如 300 ms 的练习分析），枚举仍能正常进行，
 * 而缓慢的 SD 访问永远不会在中断中执行。
 *
 * Threads: the main loop calls HAL_PCD_xxx only with OTG_FS_IRQn masked
 * (irq_off / irq_on). The HAL handle has a lock (__HAL_LOCK) that the
 * interrupt would find taken otherwise, and both sides change the same
 * endpoint registers.
 * 线程：主循环只在屏蔽 OTG_FS_IRQn 时调用 HAL_PCD_xxx（irq_off / irq_on）。
 * 否则中断可能发现 HAL 句柄的锁（__HAL_LOCK）已被占用，而且双方会修改同一组
 * 端点寄存器。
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
#include "platform.h"                   /* AB_CCM */
#include "systime.h"
#include "debug.h"
#include "testpoint.h"
#include <string.h>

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
#define IRQ_PRIO    6u                  /* below audio DMA (1/2) and Bluetooth UART (5) / 低于音频 DMA（1/2）和蓝牙 UART（5） */

/* Power-up stages, stepped by usb_poll() (picture: docs/images/usb_connect.svg):
 *   PH_OFF        clock off, pins inputs, computer sees nothing
 *   PH_MODE_WAIT  core reset and forced to device mode, waiting >= 25 ms
 *   PH_ON         HAL_PCD running, D+ pull-up on, interrupt running
 * 上电阶段，由 usb_poll() 逐步推进（图示：docs/images/usb_connect.svg）：
 *   PH_OFF        时钟关闭，引脚为输入，电脑看不到任何设备
 *   PH_MODE_WAIT  内核已复位并强制为设备模式，等待 >= 25 ms
 *   PH_ON         HAL_PCD 运行中，D+ 上拉打开，中断运行中 */
enum { PH_OFF = 0, PH_MODE_WAIT, PH_ON };

/* The PCD and HCD handles, shared with usb_host.c (usb_otg.h). CCM: CPU only.
 * PCD 与 HCD 句柄，与 usb_host.c 共用（见 usb_otg.h）。放在 CCM：仅 CPU 访问。 */
AB_CCM usb_core_t usb_core;
#define s_pcd   (usb_core.pcd)

static uint8_t  s_phase;                /* peripheral power-up stage / 外设上电阶段 */
static uint32_t s_t_mode;               /* when device mode was forced (needs 25 ms) / 强制设备模式的时刻（需等待 25 ms） */
static uint8_t  s_enabled = 1;          /* usb_enable(): app allows USB (setting + not held) / usb_enable()：应用允许 USB（设置开启且未被占用） */
static uint8_t  s_vbus, s_vbus_raw;     /* debounced / last raw VBUS pin level / 消抖后的 / 最近一次原始的 VBUS 引脚电平 */
static uint32_t s_vbus_t;               /* when the raw level last changed (ms) / 原始电平上次变化的时刻（ms） */

static usb_std_state_t s_std;           /* config + halt flags, shared with usb_std.c / 配置 + halt 标志，与 usb_std.c 共享 */
static volatile uint8_t s_suspended;    /* computer asleep (no bus activity for 3 ms) / 电脑已休眠（总线 3 ms 无活动） */
static uint8_t  s_ep0_data_sent;        /* EP0 IN data stage in flight: OUT status follows / EP0 IN 数据阶段进行中：随后是 OUT 状态阶段 */

/* Hand-over between the main loop (usb_msc.c) and the interrupt. Buffer,
 * length and byte count live in the HAL handle (IN_ep[1] / OUT_ep[1]:
 * xfer_buff, xfer_len, xfer_count); these flags say whether a transfer is
 * running and when it has finished. volatile: both sides read them.
 * 主循环（usb_msc.c）与中断之间的交接。缓冲区、长度和字节数保存在 HAL 句柄
 * 中（IN_ep[1] / OUT_ep[1]：xfer_buff、xfer_len、xfer_count）；这些标志说明
 * 传输是否正在进行、何时完成。使用 volatile：双方都会读取这些变量。 */
static volatile uint8_t s_in_busy, s_in_done;       /* EP1 IN running / complete (all packets acked) / EP1 IN 进行中 / 完成（所有包均已被确认） */
static volatile uint8_t s_out_armed, s_out_done;    /* EP1 OUT armed (a buffer is waiting) / complete / EP1 OUT 已就绪（有缓冲区在等待）/ 完成 */

/* ------------------------------------------------------------ helpers */
/* ---- 辅助函数 ---- */
/* Main-loop side of every HAL_PCD call: keep the interrupt out meanwhile.
 * 主循环一侧的每次 HAL_PCD 调用：期间把中断挡在外面。 */
static void irq_off(void) { HAL_NVIC_DisableIRQ(OTG_FS_IRQn); }
static void irq_on(void)  { if (s_phase == PH_ON) HAL_NVIC_EnableIRQ(OTG_FS_IRQn); }

/* PA11 / PA12 to the OTG_FS core (AF10), or back to plain inputs.
 * PA11 / PA12 交给 OTG_FS 内核（AF10），或恢复为普通输入。 */
static void usb_pins(int on)
{
    GPIO_InitTypeDef g = {0};
    g.Pin = AB_GPIO_MASK(PIN_USB_DM) | AB_GPIO_MASK(PIN_USB_DP);   /* both on port A / 都在端口 A */
    g.Mode = on ? GPIO_MODE_AF_PP : GPIO_MODE_INPUT;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = on ? GPIO_AF10_OTG_FS : 0u;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_USB_DM), &g);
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

/* Arm EP0 OUT for SETUP packets (up to 3 back-to-back, RM0090 34.17.5):
 * DOEPTSIZ0 (p. 1310) STUPCNT = 3, PKTCNT = 1, XFRSIZ = 3 x 8 bytes. The HAL
 * does this itself only after a bus reset, a stall and an OUT status stage
 * (stm32f4xx_hal_pcd.c); after a request without data stage nothing in
 * HAL_PCD does it, so the core-layer call USB_EP0_OutStart
 * (stm32f4xx_ll_usb.c) is used, as the old driver did after every SETUP.
 * 让 EP0 OUT 准备接收 SETUP 包（最多连续 3 个，RM0090 34.17.5）：
 * DOEPTSIZ0（p. 1310）STUPCNT = 3，PKTCNT = 1，XFRSIZ = 3 x 8 字节。HAL 只在
 * 总线复位、STALL 和 OUT 状态阶段之后自己这样做（stm32f4xx_hal_pcd.c）；
 * 对没有数据阶段的请求，HAL_PCD 中没有函数做这件事，因此这里调用内核层的
 * USB_EP0_OutStart（stm32f4xx_ll_usb.c），和旧驱动在每个 SETUP 之后的做法一样。 */
static void ep0_setup_arm(void)
{
    (void)USB_EP0_OutStart(s_pcd.Instance, 0u, (uint8_t *)s_pcd.Setup);
}

/* ------------------------------------------------------------ EP1 (bulk) */
/* ---- EP1（批量端点）---- */
/* Forget any transfer in progress (software side only; registers untouched). */
/* 丢弃正在进行的传输（仅软件侧；不动寄存器）。 */
static void ep1_reset_sw(void)
{
    s_in_busy = 0;
    s_in_done = 0;
    s_out_done = 0;
    s_out_armed = 0;
    s_std.halt_in = 0;
    s_std.halt_out = 0;
}

/* SET_CONFIGURATION 1: activate EP1 IN and OUT as 64-byte bulk endpoints
 * (RM0090 "Endpoint initialization on SetConfiguration", p. 1342).
 * HAL_PCD_EP_Open -> USB_ActivateEndpoint (stm32f4xx_ll_usb.c): MPSIZ = 64,
 * EPTYP = bulk, IN uses TX FIFO 1 (TXFNUM = 1, DIEPTXF1), SD0PID = DATA0,
 * USBAEP = active, DAINTMSK bit unmasked. Not enabled yet = NAK.
 * SET_CONFIGURATION 1：把 EP1 IN 和 OUT 激活为 64 字节批量端点
 * （RM0090 "Endpoint initialization on SetConfiguration"，p. 1342）。
 * HAL_PCD_EP_Open -> USB_ActivateEndpoint（stm32f4xx_ll_usb.c）：MPSIZ = 64，
 * EPTYP = 批量，IN 使用 TX FIFO 1（TXFNUM = 1，DIEPTXF1），SD0PID = DATA0，
 * USBAEP = 激活，解除 DAINTMSK 屏蔽。尚未使能 = 回 NAK。 */
static void ep1_open(void)
{
    (void)HAL_PCD_EP_Open(&s_pcd, USB_EP_MSC_IN, USB_BULK_SIZE, EP_TYPE_BULK);
    (void)HAL_PCD_EP_Open(&s_pcd, USB_EP_MSC_OUT, USB_BULK_SIZE, EP_TYPE_BULK);
    ep1_reset_sw();
}

/* Tell the HAL that EP1 IN has nothing more to push: its TX-FIFO-empty
 * handler (PCD_WriteEmptyTxFifo) then writes nothing and masks itself
 * (DIEPEMPMSK bit 1), so no old data reaches the FIFO later.
 * 告诉 HAL EP1 IN 已没有数据要压入：它的 TX FIFO 空处理函数
 * （PCD_WriteEmptyTxFifo）就不会再写数据，并自行屏蔽（DIEPEMPMSK bit 1），
 * 以后不会有旧数据进入 FIFO。 */
static void ep1_in_forget(void)
{
    s_pcd.IN_ep[USB_EP_MSC_IN & 0x0Fu].xfer_len = 0;
    s_pcd.IN_ep[USB_EP_MSC_IN & 0x0Fu].xfer_count = 0;
}

/* SET_CONFIGURATION 0, bus reset or power-down: stop both EP1 directions,
 * mask their interrupts, drop queued IN data.
 *   IN:  HAL_PCD_EP_Abort (USB_EPStopXfer: SNAK + EPDIS, waits until the
 *        endpoint is disabled, bounded by HAL_USB_TIMEOUT), then
 *        HAL_PCD_EP_Close and a TX FIFO 1 flush (HAL_PCD_EP_Flush).
 *   OUT: HAL_PCD_EP_Close only (USB_DeactivateEndpoint: SNAK + EPDIS,
 *        USBAEP off). HAL_PCD_EP_Abort is not used for OUT: in slave mode
 *        it waits for an RX FIFO entry and pops it (USB_EPStopXfer), which
 *        could swallow a SETUP here. The old driver used the global OUT NAK
 *        of RM0090 34.17.6; ST's own USB device stack closes like this.
 * SET_CONFIGURATION 0、总线复位或断电时：停止 EP1 的两个方向，
 * 屏蔽其中断，丢弃排队中的 IN 数据。
 *   IN：  HAL_PCD_EP_Abort（USB_EPStopXfer：SNAK + EPDIS，等待端点被禁用，
 *         最长 HAL_USB_TIMEOUT），然后 HAL_PCD_EP_Close，并刷新 TX FIFO 1
 *         （HAL_PCD_EP_Flush）。
 *   OUT： 只用 HAL_PCD_EP_Close（USB_DeactivateEndpoint：SNAK + EPDIS，
 *         关闭 USBAEP）。OUT 方向不用 HAL_PCD_EP_Abort：在非 DMA 模式下它会
 *         等待一个 RX FIFO 条目并把它弹出（USB_EPStopXfer），在这里可能会吞掉
 *         一个 SETUP。旧驱动使用 RM0090 34.17.6 的全局 OUT NAK；ST 自己的
 *         USB 设备协议栈也是这样关闭端点的。 */
static void ep1_close(void)
{
    (void)HAL_PCD_EP_Abort(&s_pcd, USB_EP_MSC_IN);
    (void)HAL_PCD_EP_Close(&s_pcd, USB_EP_MSC_IN);
    (void)HAL_PCD_EP_Close(&s_pcd, USB_EP_MSC_OUT);
    ep1_in_forget();
    (void)HAL_PCD_EP_Flush(&s_pcd, USB_EP_MSC_IN);
    ep1_reset_sw();
}

/* Start an IN transfer of len bytes on EP1 (len 0 = one empty packet).
 * HAL_PCD_EP_Transmit -> USB_EPStartXfer: PKTCNT = number of packets (the
 * last one is short unless len is a multiple of 64), endpoint enabled, and
 * the TX-FIFO-empty interrupt fills the FIFO whenever it is half empty
 * (GAHBCFG.TXFELVL = 0 after reset).
 * 在 EP1 上启动一次 len 字节的 IN 传输（len 为 0 = 一个空包）。
 * HAL_PCD_EP_Transmit -> USB_EPStartXfer：PKTCNT = 包数（除非 len 是 64 的
 * 倍数，否则最后一个包是短包），使能端点，之后每当 TX FIFO 半空时由
 * TX FIFO 空中断填充（复位后 GAHBCFG.TXFELVL = 0）。 */
void usbd_in_start(const uint8_t *buf, uint32_t len)
{
    irq_off();
    s_in_done = 0;
    s_in_busy = 1;
    /* the HAL only reads the buffer (the prototype is not const)
     * HAL 只读取该缓冲区（其原型没有 const） */
    (void)HAL_PCD_EP_Transmit(&s_pcd, USB_EP_MSC_IN, (uint8_t *)(uintptr_t)buf, len);
    irq_on();
}

/* Main loop: 1 once after the IN transfer completed (then cleared). */
/* 主循环调用：IN 传输完成后返回一次 1（随后清除）。 */
int usbd_in_done(void)
{
    if (!s_in_done) return 0;
    s_in_done = 0;
    return 1;
}

/* Receive into buf (HAL_PCD_EP_Receive: PKTCNT = len / 64 rounded up,
 * XFRSIZ = PKTCNT x 64). If EP1 OUT is still armed (a transfer cut short by
 * a reset recovery), only the destination changes in the HAL handle: the
 * endpoint registers must not be rewritten while it is enabled, and the
 * next CBW is a short packet (31 bytes) that ends that transfer anyway.
 * 接收数据到 buf（HAL_PCD_EP_Receive：PKTCNT = len / 64 向上取整，
 * XFRSIZ = PKTCNT x 64）。如果 EP1 OUT 仍处于就绪状态（某次传输因复位恢复
 * 而中断），则只在 HAL 句柄中更换目标缓冲区：端点使能期间不能重写其寄存器，
 * 而且下一个 CBW 是短包（31 字节），无论如何都会结束那次传输。 */
void usbd_out_start(uint8_t *buf, uint32_t len)
{
    irq_off();
    s_out_done = 0;
    if (s_out_armed) {
        PCD_EPTypeDef *ep = &s_pcd.OUT_ep[USB_EP_MSC_OUT & 0x0Fu];
        ep->xfer_buff = buf;
        ep->xfer_len = len;
        ep->xfer_count = 0;
    } else {
        s_out_armed = 1;
        (void)HAL_PCD_EP_Receive(&s_pcd, USB_EP_MSC_OUT, buf, len);
    }
    irq_on();
}

/* Main loop: 1 once after the OUT transfer completed; *got = bytes the
 * computer sent (HAL_PCD_EP_GetRxCount; can be more than len, up to whole
 * packets: usb_msc.c checks it).
 * 主循环调用：OUT 传输完成后返回一次 1；*got = 电脑发送的字节数
 * （HAL_PCD_EP_GetRxCount；可能超过 len，最多到整包：由 usb_msc.c 检查）。 */
int usbd_out_done(uint32_t *got)
{
    if (!s_out_done) return 0;
    s_out_done = 0;
    *got = HAL_PCD_EP_GetRxCount(&s_pcd, USB_EP_MSC_OUT);
    return 1;
}

/* STALL EP1 IN (ep & 0x80) or EP1 OUT and remember it for GET_STATUS.
 * Called from the interrupt (SET_FEATURE) and, via usbd_stall, the main loop.
 * STALL EP1 IN（ep & 0x80）或 EP1 OUT，并为 GET_STATUS 记下该状态。
 * 由中断（SET_FEATURE）调用，也经 usbd_stall 由主循环调用。 */
static void ep1_stall(uint8_t ep)
{
    if (ep & 0x80u) { (void)HAL_PCD_EP_SetStall(&s_pcd, USB_EP_MSC_IN); s_std.halt_in = 1; }
    else            { (void)HAL_PCD_EP_SetStall(&s_pcd, USB_EP_MSC_OUT); s_std.halt_out = 1; }
}

/* Main loop and ISR (SET_FEATURE) both stall; the ISR clears (CLEAR_FEATURE):
 * mask the interrupt so register and flag change together.
 * 主循环和中断服务程序（SET_FEATURE）都会设置 STALL；中断服务程序负责清除
 * （CLEAR_FEATURE）：屏蔽中断，使寄存器和标志同时改变。 */
void usbd_stall(uint8_t ep)
{
    irq_off();
    ep1_stall(ep);
    irq_on();
}

int usbd_halted(uint8_t ep)
{
    /* the ISR clears these: read through a volatile view */
    /* 中断服务程序会清除这些标志：通过 volatile 视图读取 */
    const volatile usb_std_state_t *st = &s_std;
    return ep & 0x80u ? st->halt_in : st->halt_out;
}

/* CLEAR_FEATURE(ENDPOINT_HALT) from the computer, already allowed by
 * msc_on_clear_halt(). HAL_PCD_EP_ClrStall (USB_EPClearStall) also resets
 * the data toggle to DATA0 for a bulk endpoint (USB 2.0 9.4.5).
 * 来自电脑的 CLEAR_FEATURE(ENDPOINT_HALT)，已经由 msc_on_clear_halt() 允许。
 * HAL_PCD_EP_ClrStall（USB_EPClearStall）对批量端点同时把数据翻转位复位为
 * DATA0（USB 2.0 9.4.5）。 */
static void ep1_clear_stall(uint8_t ep)
{
    if (ep & 0x80u) {
        (void)HAL_PCD_EP_ClrStall(&s_pcd, USB_EP_MSC_IN);
        s_std.halt_in = 0;
    } else {
        (void)HAL_PCD_EP_ClrStall(&s_pcd, USB_EP_MSC_OUT);
        s_std.halt_out = 0;
    }
}

/* Mass storage reset: drop the IN data in flight (endpoint disabled, TX
 * FIFO 1 flushed; s_in_busy = 0 so a late "transfer complete" is ignored).
 * EP1 OUT may stay armed (see usbd_out_start).
 * 大容量存储复位：丢弃正在传输的 IN 数据（禁用端点，刷新 TX FIFO 1；
 * s_in_busy = 0，因此迟到的“传输完成”会被忽略）。EP1 OUT 可以保持就绪
 * （见 usbd_out_start）。 */
void usbd_abort(void)
{
    irq_off();
    s_in_busy = 0;
    s_in_done = 0;
    s_out_done = 0;
    (void)HAL_PCD_EP_Abort(&s_pcd, USB_EP_MSC_IN);
    ep1_in_forget();
    (void)HAL_PCD_EP_Flush(&s_pcd, USB_EP_MSC_IN);
    irq_on();
}

/* ------------------------------------------------------------ HAL callbacks */
/* ---- HAL 回调 ----
 * The HAL_PCD_xxxCallback functions are global weak functions of
 * stm32f4xx_hal_pcd.c (USE_HAL_PCD_REGISTER_CALLBACKS = 0). This file is
 * the only one that defines them. They run inside OTG_FS_IRQHandler.
 * HAL_PCD_xxxCallback 是 stm32f4xx_hal_pcd.c 中的全局弱函数
 * （USE_HAL_PCD_REGISTER_CALLBACKS = 0）。只有本文件定义它们。它们在
 * OTG_FS_IRQHandler 中运行。 */

/* A SETUP packet arrived on EP0; the HAL has already copied its 8 bytes to
 * hpcd->Setup. usb_std_setup() (portable, unit-tested) decides the answer;
 * here it is carried out with HAL calls:
 *   1. side effects (address, open / close EP1, clear / set halt)
 *   2. then the reply: STALL, DATA IN (+ OUT status later), or IN status.
 * SET_ADDRESS: HAL_PCD_SetAddress writes DCFG.DAD at once (USB_SetDevAddress),
 * i.e. before the status stage: right for the OTG core, which answers the
 * status IN still on address 0 (RM0090 OTG_FS_DCFG, p. 1290).
 * EP0 上收到了一个 SETUP 包；HAL 已把它的 8 个字节拷贝到 hpcd->Setup。
 * 由 usb_std_setup()（可移植、有单元测试）决定如何应答；这里用 HAL 调用执行：
 *   1. 副作用（地址、打开/关闭 EP1、清除/设置 halt）
 *   2. 然后应答：STALL、DATA IN（之后是 OUT 状态阶段）或 IN 状态包。
 * SET_ADDRESS：HAL_PCD_SetAddress 立即写入 DCFG.DAD（USB_SetDevAddress），
 * 即在状态阶段之前：这对 OTG 内核是正确的，它仍在地址 0 上应答状态 IN
 * （RM0090 OTG_FS_DCFG，p. 1290）。 */
void HAL_PCD_SetupStageCallback(PCD_HandleTypeDef *hpcd)
{
    usb_ctrl_t c;
    /* A new SETUP while an old EP0 reply is still queued (the host gave up
     * on it): drop it, or the next reply would overflow the 64-byte FIFO.
     * HAL_PCD_EP_Abort does nothing if EP0 IN is idle.
     * 新的 SETUP 到来时旧的 EP0 应答仍在排队（主机已放弃它）：
     * 丢弃它，否则下一个应答会使 64 字节的 FIFO 溢出。
     * 如果 EP0 IN 空闲，HAL_PCD_EP_Abort 什么也不做。 */
    (void)HAL_PCD_EP_Abort(hpcd, 0x80u);
    (void)HAL_PCD_EP_Flush(hpcd, 0x80u);
    s_ep0_data_sent = 0;
    usb_std_setup((const uint8_t *)hpcd->Setup, &s_std, &c);

    switch (c.action) {
    case USBA_SET_ADDRESS:                          /* OTG core: before the status stage / OTG 内核：在状态阶段之前设置 */
        (void)HAL_PCD_SetAddress(hpcd, c.arg);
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
        ep1_stall(c.arg);
        break;
    case USBA_MSC_RESET:
        msc_reset();
        break;
    default:
        break;
    }

    if (c.kind == USBC_STALL) {
        /* both directions; the core clears it at the next SETUP. The HAL
         * re-arms EP0 OUT for SETUPs here (HAL_PCD_EP_SetStall, EP0).
         * 两个方向都 STALL；下一个 SETUP 到来时由内核清除。HAL 在这里
         * 重新让 EP0 OUT 准备接收 SETUP（HAL_PCD_EP_SetStall，EP0）。 */
        (void)HAL_PCD_EP_SetStall(hpcd, 0x80u);
        (void)HAL_PCD_EP_SetStall(hpcd, 0x00u);
        return;
    }
    /* one packet (every reply is < 64 bytes; USB_EPStartXfer cuts an EP0
     * IN transfer to one max-size packet) or a zero-length status
     * 一个数据包（每个应答都 < 64 字节；USB_EPStartXfer 会把 EP0 IN 传输
     * 截成一个最大长度包）或一个零长度状态包 */
    s_ep0_data_sent = c.kind == USBC_DATA_IN;
    (void)HAL_PCD_EP_Transmit(hpcd, 0x80u, (uint8_t *)(uintptr_t)c.data, s_ep0_data_sent ? c.len : 0u);
    if (!s_ep0_data_sent) ep0_setup_arm();
}

/* An IN transfer is complete (DIEPINTx.XFRC).
 *   EP0: our reply was sent -> receive the zero-length OUT status packet
 *        (HAL_PCD_EP_Receive with length 0; when it arrives the HAL re-arms
 *        EP0 for SETUPs itself, PCD_EP_OutXfrComplete_int)
 *   EP1: the whole IN transfer was sent and acknowledged -> usbd_in_done()
 * 一次 IN 传输完成（DIEPINTx.XFRC）。
 *   EP0：我们的应答已发出 -> 接收零长度的 OUT 状态包（长度为 0 的
 *        HAL_PCD_EP_Receive；收到后 HAL 自己重新让 EP0 准备接收 SETUP，
 *        见 PCD_EP_OutXfrComplete_int）
 *   EP1：整个 IN 传输已发出并被确认 -> usbd_in_done() */
void HAL_PCD_DataInStageCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum)
{
    if (epnum == 0u) {
        if (s_ep0_data_sent) {
            s_ep0_data_sent = 0;
            (void)HAL_PCD_EP_Receive(hpcd, 0x00u, 0, 0u);
        }
    } else if (epnum == (USB_EP_MSC_IN & 0x0Fu) && s_in_busy) {
        s_in_busy = 0;
        s_in_done = 1;
    }
}

/* An OUT transfer is complete (DOEPINTx.XFRC): EP0 = the status stage (the
 * HAL has re-armed EP0 for SETUPs already), EP1 = the buffer of
 * usbd_out_start() is full or a short packet ended the transfer.
 * 一次 OUT 传输完成（DOEPINTx.XFRC）：EP0 = 状态阶段（HAL 已经重新让 EP0
 * 准备接收 SETUP），EP1 = usbd_out_start() 的缓冲区已满或短包结束了传输。 */
void HAL_PCD_DataOutStageCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum)
{
    (void)hpcd;
    if (epnum == (USB_EP_MSC_OUT & 0x0Fu) && s_out_armed) {
        s_out_armed = 0;
        s_out_done = 1;
    }
}

/* Called by the HAL at "enumeration done" (GINTSTS.ENUMDNE), i.e. right
 * after the computer's bus reset (after attach, and on errors). The HAL has
 * already done the register part of RM0090 34.17.5 "Endpoint
 * initialization on USB reset" (p. 1341) at USBRST: NAK on all OUT
 * endpoints, EP0 interrupts unmasked, address 0, EP0 armed for 3 SETUPs;
 * and at ENUMDNE: EP0 max packet 64, turnaround time for our HCLK. Here:
 * EP0 opened as a 64-byte control endpoint in the HAL handle, EP1 closed,
 * unconfigured, BOT state reset.
 * 在“枚举完成”（GINTSTS.ENUMDNE）时由 HAL 调用，即电脑的总线复位刚结束时
 * （连接后以及出错时）。HAL 已在 USBRST 时完成 RM0090 34.17.5
 * "Endpoint initialization on USB reset"（p. 1341）的寄存器部分：所有 OUT 端点
 * 回 NAK、解除 EP0 中断屏蔽、地址 0、EP0 准备接收 3 个 SETUP；并在 ENUMDNE 时
 * 设置 EP0 最大包长 64 和适合我们 HCLK 的周转时间。这里：在 HAL 句柄中把 EP0
 * 打开为 64 字节控制端点，关闭 EP1，回到未配置状态，复位 BOT 状态。 */
void HAL_PCD_ResetCallback(PCD_HandleTypeDef *hpcd)
{
    (void)HAL_PCD_EP_Open(hpcd, 0x00u, USB_EP0_SIZE, EP_TYPE_CTRL);
    (void)HAL_PCD_EP_Open(hpcd, 0x80u, USB_EP0_SIZE, EP_TYPE_CTRL);
    ep1_close();
    s_std.config = 0;
    s_ep0_data_sent = 0;
    s_suspended = 0;
    msc_reset();
}

/* USBSUSP: no bus activity for 3 ms (computer asleep); WKUINT: activity again.
 * USBSUSP：总线 3 ms 无活动（电脑休眠）；WKUINT：总线重新活动。 */
void HAL_PCD_SuspendCallback(PCD_HandleTypeDef *hpcd) { (void)hpcd; s_suspended = 1; }
void HAL_PCD_ResumeCallback(PCD_HandleTypeDef *hpcd)  { (void)hpcd; s_suspended = 0; }

/* Not used: SOF is not enabled (Init.Sof_enable = 0), and the core's VBUS
 * sensing is off (Init.vbus_sensing_enable = 0: VBUS is read on a GPIO in
 * usb_poll), so the HAL never raises connect / disconnect events. Defined
 * here so that no other file can take these weak callbacks.
 * 未使用：SOF 没有打开（Init.Sof_enable = 0），内核的 VBUS 检测也已关闭
 * （Init.vbus_sensing_enable = 0：VBUS 在 usb_poll 中通过 GPIO 读取），因此
 * HAL 从不产生连接 / 断开事件。在这里定义，使其他文件不会占用这些弱回调。 */
void HAL_PCD_SOFCallback(PCD_HandleTypeDef *hpcd)        { (void)hpcd; }
void HAL_PCD_ConnectCallback(PCD_HandleTypeDef *hpcd)    { (void)hpcd; }
void HAL_PCD_DisconnectCallback(PCD_HandleTypeDef *hpcd) { (void)hpcd; }

/* ------------------------------------------------------------ interrupt */
/* ---- 中断 ---- */
/* The one OTG_FS interrupt (vector OTG_FS_IRQn, priority 6), for both roles.
 * GINTSTS.CMOD (USB_GetMode, stm32f4xx_ll_usb.c) says which role the core
 * runs: device -> HAL_PCD_IRQHandler (this file), host ->
 * HAL_HCD_IRQHandler (drv/usb_host.c's handle). The interrupt is enabled
 * only while one of the two roles has its handle set up. Each call is short
 * (one RX FIFO entry, a few 64-byte copies), so it never delays audio.
 * 唯一的 OTG_FS 中断（向量 OTG_FS_IRQn，优先级 6），两个角色共用。
 * GINTSTS.CMOD（USB_GetMode，stm32f4xx_ll_usb.c）指明内核当前运行的角色：
 * 设备 -> HAL_PCD_IRQHandler（本文件），主机 -> HAL_HCD_IRQHandler
 * （drv/usb_host.c 的句柄）。只有当两个角色之一已准备好其句柄时才使能该中断。
 * 每次调用都很短（一个 RX FIFO 条目、几次 64 字节拷贝），因此不会延误音频。 */
void OTG_FS_IRQHandler(void)
{
    TP2_HIGH();     /* scope TP2 (AB_TESTPOINTS=1): high while this interrupt runs / 示波器 TP2（AB_TESTPOINTS=1）：本中断运行期间为高电平 */
    if (USB_GetMode(USB_OTG_FS) == USB_OTG_MODE_HOST) HAL_HCD_IRQHandler(&usb_core.hcd);
    else HAL_PCD_IRQHandler(&usb_core.pcd);
    TP2_LOW();
}

/* ------------------------------------------------------------ power up/down */
/* ---- 上电/断电 ---- */
/* Stage 1: clock, peripheral reset, pins, device mode forced. The core needs
 * 25 ms after FDMOD before the mode takes effect (RM0090 OTG_FS_GUSBCFG,
 * p. 1263). HAL_PCD_Init forces the mode again and busy-waits until
 * GINTSTS.CMOD shows it (USB_SetCurrentMode, bounded by
 * HAL_USB_CURRENT_MODE_MAX_DELAY_MS). Setting PHYSEL + FDMOD here, 30 ms
 * before HAL_PCD_Init (from usb_poll), means that wait ends at once instead
 * of blocking the audio loop for 25 ms. There is no HAL call that only
 * selects the mode without waiting, hence the direct GUSBCFG write.
 * 第 1 阶段：时钟、外设复位、引脚、强制设备模式。设置 FDMOD 后内核需要
 * 25 ms 模式才生效（RM0090 OTG_FS_GUSBCFG，p. 1263）。HAL_PCD_Init 会再次
 * 强制该模式，并忙等直到 GINTSTS.CMOD 显示该模式（USB_SetCurrentMode，最长
 * HAL_USB_CURRENT_MODE_MAX_DELAY_MS）。在这里提前 30 ms 设置 PHYSEL + FDMOD
 * （HAL_PCD_Init 稍后由 usb_poll 调用），那次等待就会立即结束，而不是让音频
 * 循环阻塞 25 ms。HAL 没有只选择模式而不等待的函数，所以直接写 GUSBCFG。 */
static void core_start(void)
{
    __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();             /* whole peripheral back to reset state / 整个外设回到复位状态 */
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    usb_pins(1);
    USB_OTG_FS->GUSBCFG = (USB_OTG_FS->GUSBCFG & ~USB_OTG_GUSBCFG_FHMOD) |
                          USB_OTG_GUSBCFG_PHYSEL | USB_OTG_GUSBCFG_FDMOD;   /* embedded FS PHY, device / 内置全速 PHY，设备模式 */
    s_t_mode = millis();
    s_phase = PH_MODE_WAIT;
}

/* Stage 2: HAL_PCD_Init (RM0090 34.17.1 core init p. 1323, 34.17.3 device
 * init p. 1324: core soft reset, transceiver on, full speed, all endpoints
 * disabled, interrupt masks, D+ pull-up still off), FIFO sizes per 34.13.1
 * (p. 1249), interrupt, then HAL_PCD_Start: global interrupt on and
 * DCTL.SDIS cleared (p. 1291), which switches on the internal 1.5 k pull-up
 * on D+: that is how a full-speed device tells the computer "I am here"
 * (USB 2.0 7.1.7.3).
 * VBUS sensing of the core stays off (vbus_sensing_enable = 0 ->
 * GCCFG.NOVBUSSENS, as before): VBUS is read on a GPIO (PA8 PCB through a
 * divider, PA9 Discovery), see usb_poll. Turnaround time (TRDT = 6 for an
 * AHB clock >= 32 MHz, table 204, p. 1264) is set by the HAL at ENUMDNE.
 * 第 2 阶段：HAL_PCD_Init（RM0090 34.17.1 内核初始化 p. 1323，34.17.3 设备
 * 初始化 p. 1324：内核软复位、打开收发器、全速、禁用所有端点、中断屏蔽，
 * D+ 上拉仍关闭），按 34.13.1（p. 1249）设置 FIFO 大小，配置中断，然后
 * HAL_PCD_Start：打开全局中断并清除 DCTL.SDIS（p. 1291），这会打开 D+ 上的
 * 内部 1.5 k 上拉：全速设备就是靠这个告诉电脑“我在这里”（USB 2.0 7.1.7.3）。
 * 内核的 VBUS 检测保持关闭（vbus_sensing_enable = 0 -> GCCFG.NOVBUSSENS，
 * 与以前相同）：VBUS 通过 GPIO 读取（PCB 上经分压器接 PA8，Discovery 上为
 * PA9），见 usb_poll。周转时间（AHB 时钟 >= 32 MHz 时 TRDT = 6，table 204，
 * p. 1264）由 HAL 在 ENUMDNE 时设置。 */
static void core_init(void)
{
    memset(&usb_core, 0, sizeof usb_core);          /* State = HAL_PCD_STATE_RESET, nothing left from the host role / State = HAL_PCD_STATE_RESET，不留主机角色的任何内容 */
    s_pcd.Instance = USB_OTG_FS;
    s_pcd.Init.dev_endpoints = N_EPS;
    s_pcd.Init.speed = PCD_SPEED_FULL;
    s_pcd.Init.dma_enable = 0;
    s_pcd.Init.phy_itface = PCD_PHY_EMBEDDED;
    s_pcd.Init.Sof_enable = 0;
    s_pcd.Init.low_power_enable = 0;
    s_pcd.Init.lpm_enable = 0;
    s_pcd.Init.battery_charging_enable = 0;         /* 0: USB_CoreInit switches the transceiver on / 0：USB_CoreInit 打开收发器 */
    s_pcd.Init.vbus_sensing_enable = 0;
    s_pcd.Init.use_dedicated_ep1 = 0;
    if (HAL_PCD_Init(&s_pcd) != HAL_OK) LOGE("usb", "HAL_PCD_Init failed");   /* core stuck (clock?) / 内核卡住（时钟？） */

    (void)HAL_PCDEx_SetRxFiFo(&s_pcd, RX_WORDS);
    (void)HAL_PCDEx_SetTxFiFo(&s_pcd, 0, EP0_WORDS);
    (void)HAL_PCDEx_SetTxFiFo(&s_pcd, 1, EP1_WORDS);  /* DIEPTXF1 = EP1's FIFO, after RX and EP0 / DIEPTXF1 = EP1 的 FIFO，位于 RX 和 EP0 之后 */
    (void)HAL_PCD_EP_Flush(&s_pcd, 0x80u);           /* FIFOs empty after the new split / 重新划分后清空 FIFO */
    (void)HAL_PCD_EP_Flush(&s_pcd, USB_EP_MSC_IN);
    (void)HAL_PCD_EP_Flush(&s_pcd, 0x00u);

    s_std.config = 0;
    ep1_reset_sw();
    s_ep0_data_sent = 0;
    s_suspended = 0;

    HAL_NVIC_SetPriority(OTG_FS_IRQn, IRQ_PRIO, 0);
    HAL_NVIC_ClearPendingIRQ(OTG_FS_IRQn);          /* nothing left over from the other role / 不留另一角色遗留的中断 */
    s_phase = PH_ON;
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
    (void)HAL_PCD_Start(&s_pcd);                     /* D+ pull-up on: the computer sees us / 打开 D+ 上拉：电脑能看到我们了 */
    LOGI("usb", "connected (pull-up on)");
}

/* Everything off. usb_enable(0) ("charge only") ends here too: with the
 * pull-up off the computer sees no device, only the 5 V is used.
 * HAL_PCD_Stop: global interrupt off, DCTL.SDIS = 1 (pull-up off), TX FIFOs
 * flushed. Then the RCC reset puts every OTG register back to its reset
 * value, which also powers the transceiver down (GCCFG.PWRDWN = 0; the HAL
 * has no separate call for that), and the clock goes off.
 * 全部关闭。usb_enable(0)（“仅充电”）也走到这里：上拉关闭后电脑看不到设备，
 * 只使用 5 V。HAL_PCD_Stop：关闭全局中断，DCTL.SDIS = 1（关闭上拉），刷新
 * TX FIFO。随后 RCC 复位把所有 OTG 寄存器恢复为复位值，这也会关闭收发器
 * （GCCFG.PWRDWN = 0；HAL 没有单独的函数做这件事），最后关闭时钟。 */
static void core_stop(void)
{
    if (s_phase == PH_OFF) return;
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    if (s_phase == PH_ON) (void)HAL_PCD_Stop(&s_pcd);   /* pull-up off: the drive vanishes / 关闭上拉：U盘从电脑上消失 */
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    __HAL_RCC_USB_OTG_FS_CLK_DISABLE();
    usb_pins(0);
    s_std.config = 0;
    ep1_reset_sw();
    s_suspended = 0;
    s_phase = PH_OFF;
    msc_reset();
    LOGI("usb", "disconnected");
}

/* ------------------------------------------------------------ public */
/* ---- 公共接口 ---- */
/* Once at start-up: serial number from the chip's 96-bit unique ID
 * (HAL_GetUIDw0/1/2, at 0x1FFF7A10; BOT 4.1.1 wants at least 12 hex digits,
 * we give 24), pins as inputs. The core itself stays off until a cable
 * appears (usb_poll).
 * 启动时调用一次：用芯片的 96 位唯一 ID（HAL_GetUIDw0/1/2，位于
 * 0x1FFF7A10；BOT 4.1.1 要求至少 12 位十六进制数字，我们给出 24 位）生成
 * 序列号，引脚设为输入。内核本身保持关闭，直到检测到线缆插入（usb_poll）。 */
void usb_init(void)
{
    char sn[25];
    static const char hex[] = "0123456789ABCDEF";
    const uint32_t uid[3] = { HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2() };
    for (int w = 0; w < 3; w++)
        for (int i = 0; i < 8; i++) sn[w * 8 + i] = hex[(uid[w] >> (28 - 4 * i)) & 0xFu];
    sn[24] = 0;
    usb_std_init(sn);

    GPIO_InitTypeDef g = {0};
    g.Pin = AB_GPIO_MASK(PIN_USB_VBUS);
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = USB_VBUS_PULL;                         /* board.h: pull-down on DISC1, none on the PCB divider / board.h：DISC1 上用下拉，PCB 分压电路上不用 */
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_USB_VBUS), &g);
    usb_pins(0);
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
    uint8_t raw = (uint8_t)(HAL_GPIO_ReadPin(AB_GPIO_PORT(PIN_USB_VBUS), AB_GPIO_MASK(PIN_USB_VBUS)) == GPIO_PIN_SET);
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
