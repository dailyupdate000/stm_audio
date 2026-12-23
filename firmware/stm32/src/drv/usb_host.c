/* usb_host.c -- see usb_host.h
 * usb_host.c —— 见 usb_host.h
 *
 * OTG_FS as a USB host for one keyboard / mouse, on the STM32Cube HAL HCD
 * driver (stm32f4xx_hal_hcd.c, core layer stm32f4xx_ll_usb.c). The HAL's
 * interrupt handler (HAL_HCD_IRQHandler, called from OTG_FS_IRQHandler in
 * usb_otg.c) runs the channels; the main loop starts transfers and polls
 * their results (usbh_*() API of usb_hid.h, unchanged).
 * 把 OTG_FS 用作 USB 主机，连接一个键盘 / 鼠标，基于 STM32Cube HAL 的 HCD 驱动
 * （stm32f4xx_hal_hcd.c，内核层 stm32f4xx_ll_usb.c）。HAL 的中断处理函数
 * （HAL_HCD_IRQHandler，由 usb_otg.c 中的 OTG_FS_IRQHandler 调用）推进各个
 * 通道；主机循环启动传输并轮询结果（usb_hid.h 中的 usbh_*() API，保持不变）。
 *
 * Power-up (RM0090 34.17.1 core init p. 1323, 34.17.2 host init p. 1324):
 *   usbh_start()  clock + peripheral reset, FHMOD (forced host mode), then
 *                 the core needs 25 ms before the mode takes effect (GUSBCFG
 *                 FHMOD, p. 1263) -> PH_MODE_WAIT, finished in usbh_port_poll():
 *   host_init()   HAL_HCD_Init (core soft reset, host mode, FIFO sizes,
 *                 interrupt masks), 48 MHz PHY clock (HCFG.FSLSPCS = 01,
 *                 HFIR 48000), interrupt on, HAL_HCD_Start (port power bit
 *                 HPRT.PPWR, global interrupt)
 * 上电流程（RM0090 34.17.1 内核初始化 p. 1323，34.17.2 主机初始化 p. 1324）：
 *   usbh_start()：使能时钟 + 外设复位，设置 FHMOD（强制主机模式），之后内核需要
 *                 25 ms 模式才生效（GUSBCFG FHMOD，p. 1263）-> 进入 PH_MODE_WAIT，
 *                 由 usbh_port_poll() 完成后续步骤：
 *   host_init()： HAL_HCD_Init（内核软复位、主机模式、FIFO 大小、中断屏蔽），
 *                 48 MHz PHY 时钟（HCFG.FSLSPCS = 01，HFIR 48000），打开中断，
 *                 HAL_HCD_Start（端口电源位 HPRT.PPWR，全局中断）。
 *
 * Port (usbh_port_poll, USB 2.0 7.1.7.3 and 7.1.7.5):
 *
 *   P_WAIT --connect--> P_DEBOUNCE --100 ms--> P_RESET --60 ms--> P_ENABLE
 *      ^                    |  (unplugged)       (PRST=1)  (PRST=0)   |
 *      +--------------------+                                         |
 *      |          speed / clock mismatch: reset again with new clock  |
 *      |                                                              v
 *      +---------------- unplugged (disconnect) ---- P_READY <--20 ms-- P_RECOVER
 *
 * 端口状态机（usbh_port_poll，USB 2.0 7.1.7.3 与 7.1.7.5）：检测到连接后
 * 从 P_WAIT 进入 P_DEBOUNCE（消抖）；100 ms 后进入 P_RESET（PRST=1）；60 ms 后
 * 释放复位（PRST=0）进入 P_ENABLE；若速度与复位时的 PHY 时钟不匹配，则用新时钟
 * 重新复位；否则进入 P_RECOVER，20 ms 后到达 P_READY。任何阶段拔出（断开）都回到
 * P_WAIT。
 *
 * Connect / disconnect / port enabled come from the HAL callbacks
 * (HAL_HCD_Connect_Callback etc., from HPRT.PCDET / GINTSTS.DISCINT /
 * HPRT.PENCHNG). A low-speed device needs the 6 MHz PHY clock (HCFG.FSLSPCS
 * = 10, HFIR = 6000 clocks per 1 ms frame): the HAL selects it itself when
 * the port gets enabled (HCD_Port_IRQHandler, USB_InitFSLSPClkSel), and
 * back to 48 MHz on disconnect. After changing FSLSPCS the port must be
 * reset again (RM0090 34.17.2 step 11, p. 1324): we do that.
 * 连接 / 断开 / 端口使能来自 HAL 回调（HAL_HCD_Connect_Callback 等，源于
 * HPRT.PCDET / GINTSTS.DISCINT / HPRT.PENCHNG）。低速设备需要 6 MHz 的 PHY
 * 时钟（HCFG.FSLSPCS = 10，HFIR = 每个 1 ms 帧 6000 个时钟）：端口使能时由 HAL
 * 自己选择（HCD_Port_IRQHandler，USB_InitFSLSPClkSel），断开时恢复 48 MHz。
 * 修改 FSLSPCS 后必须重新复位端口（RM0090 34.17.2 step 11，p. 1324）：这一步由
 * 我们完成。
 *
 * Transfers (RM0090 34.17.4 "Host programming model", pp. 1325-1341), all
 * in the HAL: HAL_HCD_HC_Init programs HCCHAR (device address, endpoint,
 * direction, type, max packet; LSDEV stays 0 for a low-speed device on our
 * own port) and the channel interrupt masks; HAL_HCD_HC_SubmitRequest
 * programs HCTSIZ (bytes, packets, PID), sets ODDFRM for interrupt
 * channels (next frame, p. 1336 step a), enables the channel and writes OUT
 * data to the FIFO; the interrupt handler reads IN data from the RX FIFO,
 * re-enables the channel after each full packet (fig. 399, p. 1331), halts
 * the channel after XFRC / NAK / STALL / errors and reports the result in
 * HAL_HCD_HC_NotifyURBChange_Callback.
 * 传输（RM0090 34.17.4 "Host programming model"，pp. 1325-1341）全部由 HAL
 * 完成：HAL_HCD_HC_Init 配置 HCCHAR（设备地址、端点、方向、类型、最大包长；
 * 直接接在我们端口上的低速设备 LSDEV 保持为 0）和通道中断屏蔽；
 * HAL_HCD_HC_SubmitRequest 配置 HCTSIZ（字节数、包数、PID），对中断通道设置
 * ODDFRM（下一帧，p. 1336 step a），使能通道，并把 OUT 数据写入 FIFO；中断处理
 * 函数从 RX FIFO 读出 IN 数据，每收到一个满包后再次使能通道（fig. 399，
 * p. 1331），在 XFRC / NAK / STALL / 出错后停止通道，并在
 * HAL_HCD_HC_NotifyURBChange_Callback 中报告结果。
 *
 * What the HAL does on its own, and what this file adds on top:
 *   - control IN NAK ("not ready yet"): the HAL enables the channel again
 *     by itself; we stop it after the step's time limit (600 ms)
 *   - control OUT NAK (SETUP / status): the HAL halts and reports
 *     URB_NOTREADY; we send it again (same data) until the time limit
 *   - interrupt IN NAK = "no new report": ends that poll (UH_NAK)
 *   - transaction errors: the HAL retries control transfers 3 times
 *     (ErrCnt, p. 1330 "error count == 3") then reports URB_ERROR; for an
 *     OUT packet we put the data back into the FIFO for each retry (the
 *     HAL does not). On an interrupt pipe an error is reported at once,
 *     the next poll is a new try anyway
 * HAL 自己做的事，以及本文件在其上增加的：
 *   - 控制 IN 的 NAK（“尚未就绪”）：HAL 自己再次使能通道；我们在该阶段的时间
 *     限制（600 ms）到了之后停止它
 *   - 控制 OUT 的 NAK（SETUP / 状态）：HAL 停止通道并报告 URB_NOTREADY；我们
 *     重新发送（相同数据），直到时间限制
 *   - 中断 IN 的 NAK =“没有新报告”：本次轮询结束（UH_NAK）
 *   - 传输错误：HAL 对控制传输重试 3 次（ErrCnt，p. 1330 "error count == 3"），
 *     然后报告 URB_ERROR；对 OUT 包，每次重试时由我们把数据重新放入 FIFO（HAL
 *     不做这件事）。中断管道上的错误立即报告，下一次轮询本来就是新的尝试
 *
 * HINT: if a device never enumerates, the console command "usb" shows the
 *       port state, speed and error count. A port that keeps going back to
 *       P_WAIT means VBUS collapses (current limit, bad cable) or D+/D- are
 *       swapped; "usb errors" growing means a bad connection.
 * 提示：如果设备始终无法枚举，控制台命令 "usb" 会显示端口状态、速度和错误计数。
 *       端口不断回到 P_WAIT 说明 VBUS 跌落（限流、线缆不良）或 D+/D- 接反；
 *       "usb errors" 不断增长说明连接不良。
 * HINT: RM0090 34.17.4 pseudo-code (pp. 1328-1336) is what HCD_HC_IN_IRQHandler
 *       / HCD_HC_OUT_IRQHandler in stm32f4xx_hal_hcd.c implement.
 * 提示：stm32f4xx_hal_hcd.c 中的 HCD_HC_IN_IRQHandler / HCD_HC_OUT_IRQHandler
 *       实现的就是 RM0090 34.17.4 的伪代码（pp. 1328-1336）。
 */
#include "usb_host.h"
#include "usb_hid.h"
#include "usb_otg.h"                    /* usb_core: the HCD handle (union with the PCD one) / usb_core：HCD 句柄（与 PCD 句柄共用 union） */
#include "board.h"
#include "systime.h"
#include "debug.h"
#include <string.h>

#define s_hcd   (usb_core.hcd)

/* Host channel registers, only for the two reads / writes the HAL has no
 * call for (ch_enabled, ch_kill). Same address as USBx_HC() in
 * stm32f4xx_ll_usb.h, which needs a local USBx_BASE variable.
 * 主机通道寄存器，只用于 HAL 没有对应函数的两处读 / 写（ch_enabled、ch_kill）。
 * 地址与 stm32f4xx_ll_usb.h 中的 USBx_HC() 相同（后者需要一个局部变量
 * USBx_BASE）。 */
#define HC(n)   ((USB_OTG_HostChannelTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_CHANNEL_BASE + (n) * USB_OTG_HOST_CHANNEL_SIZE))
#define HPRT    (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_HOST_PORT_BASE))

/* HPRT bits that are cleared by writing 1 (rc_w1, p. 1283-1285). PENA is
 * one of them: writing 1 back DISABLES the port. Every read-modify-write of
 * HPRT must mask them out.
 * HPRT 中写 1 清除的位（rc_w1，p. 1283-1285）。PENA 也是其中之一：把 1 写回去会
 * "禁用"端口。对 HPRT 的每次读-改-写都必须屏蔽这些位。 */
#define HPRT_W1C    (USB_OTG_HPRT_PENA | USB_OTG_HPRT_PCDET | USB_OTG_HPRT_PENCHNG | USB_OTG_HPRT_POCCHNG)

#define CH_CTRL_OUT 0u
#define CH_CTRL_IN  1u
#define CH_INTR(p)  (2u + (p))
#define N_CH        4u
#define N_HW_CH     8u              /* OTG_FS host channels (RM0090 34.6.3 p. 1241) / OTG_FS 主机通道数（RM0090 34.6.3 p. 1241） */
#define IRQ_PRIO    6u              /* same as the device role: below audio DMA (1/2) and Bluetooth UART (5) / 与设备角色相同：低于音频 DMA（1/2）和蓝牙 UART（5） */

#define STEP_LIMIT_MS 600u          /* one control stage: device may NAK up to 500 ms (USB 2.0 9.2.6.4) / 单个控制阶段：设备最多可 NAK 500 ms（USB 2.0 9.2.6.4） */
#define HALT_LIMIT_MS 20u           /* CHH should come within a frame or two / CHH 应在一两帧内到来 */

/* ------------------------------------------------------------ state */
enum { PH_OFF, PH_MODE_WAIT, PH_ON };
enum { P_WAIT, P_DEBOUNCE, P_RESET, P_ENABLE, P_RECOVER, P_READY, P_GIVEUP };
enum { CS_IDLE, CS_RUN, CS_HALT };              /* channel state / 通道状态 */
enum { R_RETRY = 9 };                           /* internal result: send again / 内部结果：再次发送 */

/* Per channel, what the main loop waits for. Everything about the transfer
 * itself (address, endpoint, type, max packet, buffer, length, byte count,
 * data toggle, error count) is in the HAL handle, s_hcd.hc[n].
 * ev: set by HAL_HCD_HC_NotifyURBChange_Callback (interrupt), read and
 * cleared by ch_poll: UH_BUSY = nothing yet, UH_OK / UH_NAK / UH_STALL /
 * UH_ERR = final (the HAL has already halted the channel), R_RETRY =
 * control OUT not accepted: send again.
 * 每个通道上主循环在等待什么。传输本身的一切（地址、端点、类型、最大包长、
 * 缓冲区、长度、字节数、数据翻转位、错误计数）都在 HAL 句柄 s_hcd.hc[n] 中。
 * ev：由 HAL_HCD_HC_NotifyURBChange_Callback（中断）设置，由 ch_poll 读取并清除：
 * UH_BUSY = 还没有结果，UH_OK / UH_NAK / UH_STALL / UH_ERR = 最终结果（HAL 已
 * 停止通道），R_RETRY = 控制 OUT 未被接受：再次发送。 */
typedef struct {
    volatile uint8_t state;                     /* CS_xxx; the callback ignores channels not in CS_RUN / CS_xxx；不在 CS_RUN 的通道其回调被忽略 */
    volatile int8_t  ev;
    int8_t   res;                               /* result to report after the halt / 停止后要报告的结果 */
    uint32_t t0, t_halt;
} chan_t;

static uint8_t  s_phase, s_port, s_resets, s_low;
static uint8_t  s_rst_low;                      /* PHY clock was 6 MHz during the last port reset / 最近一次端口复位时 PHY 时钟为 6 MHz */
static volatile uint8_t s_conn, s_port_en;      /* HAL callbacks: device connected / port enabled / HAL 回调：设备已连接 / 端口已使能 */
static volatile uint8_t s_clk_low;              /* PHY clock now 6 MHz (mirrors what the HAL set) / PHY 时钟当前为 6 MHz（与 HAL 的设置一致） */
static uint32_t s_t_phase, s_t_port;
static volatile uint32_t s_errors;
static chan_t   s_ch[N_CH];

/* control transfer: SETUP -> optional DATA IN -> STATUS
 * 控制传输：SETUP -> 可选的 DATA IN -> STATUS */
enum { C_IDLE, C_SETUP, C_DATA, C_STATUS };
static struct {
    uint8_t  setup[8] __attribute__((aligned(4)));  /* kept: sent again on a NAK / 保留：NAK 时重新发送 */
    uint8_t *data;
    uint16_t len, got;
    uint8_t  stage, dev, mps0;
} s_ctl;

/* interrupt pipes: bit p = pipe p opened (address, endpoint and max packet
 * are in s_hcd.hc[CH_INTR(p)], set by HAL_HCD_HC_Init in usbh_intr_open)
 * 中断管道：bit p = 管道 p 已打开（地址、端点和最大包长保存在
 * s_hcd.hc[CH_INTR(p)] 中，由 usbh_intr_open 里的 HAL_HCD_HC_Init 设置） */
static uint8_t s_pipe_open;

/* ------------------------------------------------------------ helpers */
/* Main-loop side of every HAL_HCD call: keep the interrupt out meanwhile
 * (the HAL handle has a lock, and both sides change the channel registers).
 * 主循环一侧的每次 HAL_HCD 调用：期间把中断挡在外面（HAL 句柄有锁，而且双方
 * 都会修改通道寄存器）。 */
static void irq_off(void) { HAL_NVIC_DisableIRQ(OTG_FS_IRQn); }
static void irq_on(void)  { if (s_phase == PH_ON) HAL_NVIC_EnableIRQ(OTG_FS_IRQn); }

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

/* Write HPRT.PRST (1 = SE0 reset on the bus). HAL_HCD_ResetPort
 * (USB_ResetPort, stm32f4xx_ll_usb.c) does the same two writes but
 * busy-waits 100 ms + 10 ms with HAL_GetTick in between: far too long for
 * the main loop (audio keeps playing). So the bit is written here, and
 * usbh_port_poll times the 60 ms without blocking. The interrupt is masked:
 * the HAL's port handler writes HPRT too.
 * 写 HPRT.PRST（1 = 在总线上输出 SE0 复位）。HAL_HCD_ResetPort
 * （USB_ResetPort，stm32f4xx_ll_usb.c）做的是同样的两次写入，但中间用
 * HAL_GetTick 忙等 100 ms + 10 ms：对主循环来说太长了（音频还在播放）。所以
 * 在这里写该位，由 usbh_port_poll 不阻塞地计时 60 ms。期间屏蔽中断：HAL 的
 * 端口处理函数也会写 HPRT。 */
static void port_reset_bit(int on)
{
    irq_off();
    uint32_t h = HPRT & ~HPRT_W1C;
    HPRT = on ? (h | USB_OTG_HPRT_PRST) : (h & ~USB_OTG_HPRT_PRST);
    irq_on();
}

/* ------------------------------------------------------------ channels */
/* 1 while channel n is enabled (HCCHAR.CHENA). The HAL has no call that
 * returns this, and its own channel state (hc[n].state) is not cleared when
 * a halt we asked for completes.
 * 通道 n 使能期间为 1（HCCHAR.CHENA）。HAL 没有返回该状态的函数，而且我们
 * 请求的停止完成时，HAL 自己的通道状态（hc[n].state）不会被清除。 */
static int ch_enabled(uint8_t n)
{
    return (HC(n)->HCCHAR & USB_OTG_HCCHAR_CHENA) != 0u;
}

/* Stop channel n for good (time limit, retry, abort). The HAL's own halt
 * (HAL_HCD_HC_Halt -> USB_HC_Halt: CHDIS + CHENA, p. 1325 "Halting a
 * channel") would let its interrupt handler restart the channel when the
 * CHH arrives (control NAK / error: "re-activate the channel"). So first
 * hc[n].state = HC_HALTED and only CHH unmasked in HCINTMSK (no HAL call
 * for that mask): then the handler just clears CHH and returns, without a
 * callback. HAL_HCD_HC_Init restores the masks at the next start.
 * 彻底停止通道 n（时间限制、重试、中止）。HAL 自己的停止
 * （HAL_HCD_HC_Halt -> USB_HC_Halt：CHDIS + CHENA，p. 1325 "Halting a channel"）
 * 会让它的中断处理函数在 CHH 到来时重新启动通道（控制传输的 NAK / 错误：
 * "re-activate the channel"）。所以先设 hc[n].state = HC_HALTED，并在 HCINTMSK
 * 中只保留 CHH（HAL 没有设置该屏蔽的函数）：这样处理函数只清除 CHH 就返回，
 * 不产生回调。下次启动时 HAL_HCD_HC_Init 会恢复这些屏蔽位。 */
static void ch_kill(uint8_t n, uint32_t now)
{
    irq_off();
    s_ch[n].state = CS_HALT;
    s_ch[n].t_halt = now;
    s_hcd.hc[n].state = HC_HALTED;
    HC(n)->HCINTMSK = USB_OTG_HCINTMSK_CHHM;
    if (ch_enabled(n)) (void)HAL_HCD_HC_Halt(&s_hcd, n);
    irq_on();
}

/* (Re)start channel n with the parameters in s_hcd.hc[n] (RM0090 34.17.4
 * "Channel initialization" steps 4-6, p. 1325): HAL_HCD_HC_Init, then
 * HAL_HCD_HC_SubmitRequest. token 0 = SETUP PID, 1 = data (control: DATA1;
 * interrupt: the HAL's data toggle hc[n].toggle_in).
 * 用 s_hcd.hc[n] 中的参数（重新）启动通道 n（RM0090 34.17.4 "Channel
 * initialization" steps 4-6，p. 1325）：HAL_HCD_HC_Init，然后
 * HAL_HCD_HC_SubmitRequest。token 0 = SETUP PID，1 = 数据（控制传输：DATA1；
 * 中断传输：HAL 的数据翻转位 hc[n].toggle_in）。 */
static void ch_go(uint8_t n, uint8_t token, uint8_t *buf, uint16_t len)
{
    HCD_HCTypeDef *hc = &s_hcd.hc[n];
    irq_off();
    (void)HAL_HCD_HC_Init(&s_hcd, n, (uint8_t)(hc->ep_num | (hc->ep_is_in ? 0x80u : 0u)), hc->dev_addr,
                          hc->speed, hc->ep_type, hc->max_packet);
    s_ch[n].ev = UH_BUSY;
    s_ch[n].state = CS_RUN;
    (void)HAL_HCD_HC_SubmitRequest(&s_hcd, n, hc->ep_is_in, hc->ep_type, token, buf, len, 0u);
    irq_on();
}

/* Store the channel parameters in the HAL handle and start (t0 = start of
 * this control stage / poll, for the time limit).
 * 把通道参数保存到 HAL 句柄中并启动（t0 = 本控制阶段 / 本次轮询的开始时刻，
 * 用于时间限制）。 */
static void ch_start(uint8_t n, uint8_t dev, uint8_t ep, uint8_t type, uint8_t is_in, uint8_t mps,
                     uint8_t token, uint8_t *buf, uint16_t len)
{
    HCD_HCTypeDef *hc = &s_hcd.hc[n];
    hc->dev_addr = dev;
    hc->ep_num = ep;
    hc->ep_is_in = is_in;
    hc->ep_type = type;
    hc->max_packet = mps ? mps : 8u;
    hc->speed = s_low ? HCD_DEVICE_SPEED_LOW : HCD_DEVICE_SPEED_FULL;
    s_ch[n].t0 = millis();
    ch_go(n, token, buf, len);
}

/* Control OUT answered with NAK: send the same packet again. The OUT data
 * pointer and length are unchanged in the HAL handle; the SETUP PID is
 * recognised by hc[n].data_pid.
 * 控制 OUT 收到 NAK：再次发送同一个包。HAL 句柄中 OUT 数据指针和长度保持不变；
 * 通过 hc[n].data_pid 识别 SETUP PID。 */
static void ch_retry(uint8_t n)
{
    HCD_HCTypeDef *hc = &s_hcd.hc[n];
    ch_go(n, hc->data_pid == HC_PID_SETUP ? 0u : 1u, hc->xfer_buff, (uint16_t)hc->xfer_len);
}

/* Advance channel n; returns UH_BUSY or the final UH_xxx (once).
 * 推进通道 n 的状态；返回 UH_BUSY 或最终的 UH_xxx（只返回一次）。 */
static int ch_poll(uint8_t n)
{
    chan_t *c = &s_ch[n];
    uint32_t now = millis();
    if (c->state == CS_IDLE) return UH_ERR;

    if (c->state == CS_RUN) {
        irq_off();
        int8_t ev = c->ev;
        c->ev = UH_BUSY;
        irq_on();
        if (ev == UH_BUSY) {
            if (now - c->t0 <= STEP_LIMIT_MS) return UH_BUSY;
            c->res = UH_ERR;                        /* device silent / NAKs too long (unplugged mid-transfer?) / 设备无响应 / NAK 太久（传输中途被拔出？） */
        } else if (ev == R_RETRY) {
            c->res = now - c->t0 < STEP_LIMIT_MS ? R_RETRY : UH_ERR;
        } else {
            c->state = CS_IDLE;                     /* final: the HAL has halted the channel / 最终结果：HAL 已停止通道 */
            return ev;
        }
        ch_kill(n, now);
    }
    /* CS_HALT: wait for the core to confirm (CHENA cleared at CHH)
     * CS_HALT：等待内核确认（CHH 时 CHENA 被清除） */
    if (ch_enabled(n)) {
        if (now - c->t_halt < HALT_LIMIT_MS) return UH_BUSY;
        s_errors++;                                 /* never confirmed: use it anyway / 始终未确认：仍然继续使用 */
    }
    if (c->res == R_RETRY) { ch_retry(n); return UH_BUSY; }
    c->state = CS_IDLE;
    return c->res;
}

/* ------------------------------------------------------------ HAL callbacks */
/* The HAL_HCD_xxx_Callback functions are global weak functions of
 * stm32f4xx_hal_hcd.c (USE_HAL_HCD_REGISTER_CALLBACKS = 0); this file is
 * the only one that defines them. They run inside OTG_FS_IRQHandler.
 * HAL_HCD_xxx_Callback 是 stm32f4xx_hal_hcd.c 中的全局弱函数
 * （USE_HAL_HCD_REGISTER_CALLBACKS = 0）；只有本文件定义它们。它们在
 * OTG_FS_IRQHandler 中运行。 */

/* A transfer on channel chnum changed state. Map the HAL's URB state to
 * the UH_xxx result ch_poll returns:
 *   URB_DONE      -> UH_OK
 *   URB_STALL     -> UH_STALL
 *   URB_ERROR     -> UH_ERR (3 transaction errors, babble, ...)
 *   URB_NOTREADY  NAK or a retried error (hc.ErrCnt > 0):
 *                 interrupt IN: UH_NAK, or UH_ERR after an error
 *                 control OUT:  NAK -> R_RETRY (the HAL does not send it
 *                               again); error -> the HAL has enabled the
 *                               channel again, we refill its FIFO
 *                 control IN:   nothing, the HAL has enabled the channel
 *                               again by itself
 *   URB_IDLE      (halted after a frame overrun, FRMOR) -> UH_ERR
 * 通道 chnum 上的传输状态改变。把 HAL 的 URB 状态映射为 ch_poll 返回的 UH_xxx：
 *   URB_DONE      -> UH_OK
 *   URB_STALL     -> UH_STALL
 *   URB_ERROR     -> UH_ERR（3 次传输错误、babble 等）
 *   URB_NOTREADY  NAK 或一次被重试的错误（hc.ErrCnt > 0）：
 *                 中断 IN：UH_NAK，出错时为 UH_ERR
 *                 控制 OUT：NAK -> R_RETRY（HAL 不会重新发送）；出错 -> HAL
 *                           已再次使能通道，由我们重新填充其 FIFO
 *                 控制 IN：不处理，HAL 已自己再次使能通道
 *   URB_IDLE      （帧溢出 FRMOR 后被停止）-> UH_ERR */
void HAL_HCD_HC_NotifyURBChange_Callback(HCD_HandleTypeDef *hhcd, uint8_t chnum, HCD_URBStateTypeDef urb_state)
{
    if (chnum >= N_CH || s_ch[chnum].state != CS_RUN) return;   /* not ours, or halted by us / 不是我们的，或已被我们停止 */
    const HCD_HCTypeDef *hc = &hhcd->hc[chnum];
    chan_t *c = &s_ch[chnum];
    switch (urb_state) {
    case URB_DONE:
        c->ev = UH_OK;
        break;
    case URB_STALL:
        c->ev = UH_STALL;
        break;
    case URB_NOTREADY:
        if (hc->ErrCnt) s_errors++;
        if (hc->ep_type == EP_TYPE_INTR) {
            c->ev = hc->ErrCnt ? UH_ERR : UH_NAK;
        } else if (!hc->ep_is_in) {
            if (!hc->ErrCnt) {
                c->ev = R_RETRY;                    /* NAK: channel halted, ch_poll sends again / NAK：通道已停止，由 ch_poll 重新发送 */
            } else if (hc->xfer_len) {
                /* error, try 1 or 2 of 3: the HAL has enabled the OUT channel
                 * again (HCD_HC_OUT_IRQHandler, "re-activate the channel")
                 * but not refilled the TX FIFO, whose packet was used up by
                 * the failed try. Put the same bytes in again
                 * (USB_WritePacket, core layer), as USB_HC_StartXfer does.
                 * 出错，3 次中的第 1 或第 2 次：HAL 已再次使能该 OUT 通道
                 * （HCD_HC_OUT_IRQHandler，"re-activate the channel"），但没有
                 * 重新填充 TX FIFO，而 FIFO 中的包已被失败的那次尝试用掉。
                 * 重新写入相同的字节（USB_WritePacket，内核层），与
                 * USB_HC_StartXfer 的做法相同。 */
                (void)USB_WritePacket(hhcd->Instance, hc->xfer_buff, chnum, (uint16_t)hc->xfer_len, 0u);
            }
        }
        break;
    default:                                        /* URB_ERROR, URB_IDLE / URB_ERROR、URB_IDLE */
        s_errors++;
        c->ev = UH_ERR;
        break;
    }
}

/* Port events (HCD_Port_IRQHandler / DISCINT in HAL_HCD_IRQHandler). On a
 * disconnect the HAL has flushed the FIFOs and set the 48 MHz clock again.
 * 端口事件（HAL_HCD_IRQHandler 中的 HCD_Port_IRQHandler / DISCINT）。断开时
 * HAL 已经清空 FIFO 并重新设为 48 MHz 时钟。 */
void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *hhcd)
{
    (void)hhcd;
    s_conn = 1;
}

void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *hhcd)
{
    (void)hhcd;
    s_conn = 0;
    s_port_en = 0;
    s_clk_low = 0;
}

/* Port enabled after a reset: the HAL has just chosen the PHY clock for
 * the device's speed (6 MHz low speed, 48 MHz full speed).
 * 复位后端口已使能：HAL 刚刚按设备速度选择了 PHY 时钟（低速 6 MHz，全速 48 MHz）。 */
void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *hhcd)
{
    s_clk_low = HAL_HCD_GetCurrentSpeed(hhcd) == HCD_DEVICE_SPEED_LOW;
    s_port_en = 1;
}

void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *hhcd)
{
    (void)hhcd;
    s_port_en = 0;
}

/* ------------------------------------------------------------ transfer API (usb_hid.h) */
void usbh_ctrl_start(uint8_t dev, uint8_t mps0, const uint8_t setup[8], uint8_t *data)
{
    for (int i = 0; i < 8; i++) s_ctl.setup[i] = setup[i];
    s_ctl.dev = dev; s_ctl.mps0 = mps0; s_ctl.data = data;
    s_ctl.len = (uint16_t)(setup[6] | (setup[7] << 8));
    s_ctl.got = 0;
    s_ctl.stage = C_SETUP;
    /* SETUP stage: the 8 request bytes with PID SETUP (token 0 -> HC_PID_SETUP, RM0090 p. 1332)
     * SETUP 阶段：以 PID SETUP 发送 8 个请求字节（token 0 -> HC_PID_SETUP，RM0090 p. 1332） */
    ch_start(CH_CTRL_OUT, dev, 0, EP_TYPE_CTRL, 0, mps0, 0, s_ctl.setup, 8);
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
            ch_start(CH_CTRL_IN, s_ctl.dev, 0, EP_TYPE_CTRL, 1, s_ctl.mps0, 1, s_ctl.data, s_ctl.len);
        } else {                                            /* no data: status is an IN zero-length packet / 无数据：状态阶段为 IN 零长度包 */
            s_ctl.stage = C_STATUS;
            ch_start(CH_CTRL_IN, s_ctl.dev, 0, EP_TYPE_CTRL, 1, s_ctl.mps0, 1, 0, 0);
        }
        return UH_BUSY;
    case C_DATA: {
        uint32_t k = HAL_HCD_HC_GetXferCount(&s_hcd, CH_CTRL_IN);
        s_ctl.got = (uint16_t)(k > s_ctl.len ? s_ctl.len : k);
        s_ctl.stage = C_STATUS;                             /* status after IN data: OUT zero-length, DATA1 (the HAL forces DATA1) / IN 数据后的状态阶段：OUT 零长度包，DATA1（由 HAL 强制） */
        ch_start(CH_CTRL_OUT, s_ctl.dev, 0, EP_TYPE_CTRL, 0, s_ctl.mps0, 1, 0, 0);
        return UH_BUSY;
    }
    default:                                                /* C_STATUS */
        s_ctl.stage = C_IDLE;
        *got = s_ctl.got;
        return UH_OK;
    }
}

/* After SET_CONFIGURATION an interrupt pipe starts with DATA0 (USB 2.0
 * 9.1.1.5, p. 271): hc.toggle_in = 0. The HAL flips it after every report
 * (XFRC) and not on a NAK, so it stays right from poll to poll.
 * SET_CONFIGURATION 之后中断管道以 DATA0 开始（USB 2.0 9.1.1.5，p. 271）：
 * hc.toggle_in = 0。HAL 在每份报告（XFRC）之后翻转它，NAK 时不翻转，所以它在
 * 各次轮询之间始终正确。 */
void usbh_intr_open(uint8_t pipe, uint8_t dev, uint8_t ep, uint8_t mps)
{
    if (pipe > 1u) return;
    uint8_t n = (uint8_t)CH_INTR(pipe);
    irq_off();
    (void)HAL_HCD_HC_Init(&s_hcd, n, (uint8_t)(ep | 0x80u), dev,
                          s_low ? HCD_DEVICE_SPEED_LOW : HCD_DEVICE_SPEED_FULL, EP_TYPE_INTR, mps ? mps : 8u);
    s_hcd.hc[n].toggle_in = 0;
    s_pipe_open |= (uint8_t)(1u << pipe);
    irq_on();
}

void usbh_intr_start(uint8_t pipe, uint8_t *buf)
{
    if (pipe > 1u || !(s_pipe_open & (1u << pipe))) return;
    HCD_HCTypeDef *hc = &s_hcd.hc[CH_INTR(pipe)];
    ch_start((uint8_t)CH_INTR(pipe), hc->dev_addr, hc->ep_num, EP_TYPE_INTR, 1, (uint8_t)hc->max_packet,
             1, buf, hc->max_packet);
}

int usbh_intr_poll(uint8_t pipe, uint16_t *got)
{
    if (pipe > 1u) return UH_ERR;
    int r = ch_poll((uint8_t)CH_INTR(pipe));
    if (r == UH_OK) *got = (uint16_t)HAL_HCD_HC_GetXferCount(&s_hcd, (uint8_t)CH_INTR(pipe));
    return r;
}

void usbh_xfer_abort(void)
{
    for (uint8_t n = 0; n < N_CH; n++) {
        if (s_ch[n].state != CS_IDLE && s_phase == PH_ON) {
            uint32_t t = millis();
            ch_kill(n, t);
            while (ch_enabled(n) && millis() - t < 2u) { }  /* the interrupt handles CHH; < 1 frame normally / 由中断处理 CHH；通常不到 1 帧 */
        }
        s_ch[n].state = CS_IDLE;
    }
    s_ctl.stage = C_IDLE;
    s_pipe_open = 0;
}

/* ------------------------------------------------------------ power */
/* Stage 1 (see usb_otg.c core_start for the same idea): clock, peripheral
 * reset, pins, host mode forced. HAL_HCD_Init (in host_init, 30 ms later)
 * forces the mode again and busy-waits until GINTSTS.CMOD shows it
 * (USB_SetCurrentMode); with FHMOD already 30 ms old that wait ends at once.
 * No HAL call selects the mode without waiting: direct GUSBCFG write.
 * The interrupt stays off until host_init.
 * 第 1 阶段（与 usb_otg.c 的 core_start 思路相同）：时钟、外设复位、引脚、
 * 强制主机模式。HAL_HCD_Init（30 ms 后在 host_init 中调用）会再次强制该模式，
 * 并忙等直到 GINTSTS.CMOD 显示该模式（USB_SetCurrentMode）；FHMOD 已设置 30 ms，
 * 这次等待会立即结束。HAL 没有不等待就选择模式的函数：所以直接写 GUSBCFG。
 * 在 host_init 之前中断保持关闭。 */
void usbh_start(void)
{
    if (s_phase != PH_OFF) return;
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    usb_pins(1);
    USB_OTG_FS->GUSBCFG = (USB_OTG_FS->GUSBCFG & ~USB_OTG_GUSBCFG_FDMOD) |
                          USB_OTG_GUSBCFG_PHYSEL | USB_OTG_GUSBCFG_FHMOD;   /* embedded FS PHY, host / 内置全速 PHY，主机模式 */
    for (uint8_t n = 0; n < N_CH; n++) s_ch[n].state = CS_IDLE;
    s_ctl.stage = C_IDLE;
    s_pipe_open = 0;
    s_conn = s_port_en = s_clk_low = 0;
    s_t_phase = millis();
    s_phase = PH_MODE_WAIT;
    s_port = P_WAIT;
    s_low = 0;
    LOGI("usbh", "host mode on");
}

/* Host init (RM0090 34.17.2, p. 1324), after the 25 ms mode switch.
 *   HAL_HCD_Init: core soft reset, transceiver on, host mode, VBUS sensing
 *     off (GCCFG.NOVBUSSENS: our 5 V comes from a switch that usb_port.c
 *     controls, not from the OTG_FS VBUS pin), FIFO sizes (USB_HostInit,
 *     OTG_FS: RX 128, non-periodic TX 96, periodic TX 64 words; the HAL
 *     has no call to change them), channel and global interrupt masks
 *   USB_InitFSLSPClkSel (core layer, stm32f4xx_ll_usb.c): 48 MHz PHY
 *     clock + HFIR 48000 for the first reset; USB_HostInit leaves FSLSPCS
 *     at its reset value
 *   SOF interrupt masked (USB_MASK_INTERRUPT): not used, it would fire
 *     every 1 ms
 *   HAL_HCD_Start: port power bit HPRT.PPWR (the real 5 V: usb_port.c),
 *     global interrupt on
 * 主机初始化（RM0090 34.17.2，p. 1324），在 25 ms 模式切换之后进行。
 *   HAL_HCD_Init：内核软复位、打开收发器、主机模式、关闭 VBUS 检测
 *     （GCCFG.NOVBUSSENS：我们的 5 V 来自 usb_port.c 控制的电源开关，而不是
 *     OTG_FS 的 VBUS 引脚）、FIFO 大小（USB_HostInit，OTG_FS：RX 128、非周期
 *     TX 96、周期 TX 64 字；HAL 没有修改它们的函数）、通道和全局中断屏蔽
 *   USB_InitFSLSPClkSel（内核层，stm32f4xx_ll_usb.c）：第一次复位使用 48 MHz
 *     PHY 时钟 + HFIR 48000；USB_HostInit 不修改 FSLSPCS 的复位值
 *   屏蔽 SOF 中断（USB_MASK_INTERRUPT）：未使用，否则每 1 ms 触发一次
 *   HAL_HCD_Start：端口电源位 HPRT.PPWR（真正的 5 V 由 usb_port.c 控制），
 *     打开全局中断 */
static void host_init(void)
{
    memset(&usb_core, 0, sizeof usb_core);          /* State = HAL_HCD_STATE_RESET, nothing left from the device role / State = HAL_HCD_STATE_RESET，不留设备角色的任何内容 */
    s_hcd.Instance = USB_OTG_FS;
    s_hcd.Init.Host_channels = N_HW_CH;
    s_hcd.Init.speed = HCD_SPEED_FULL;
    s_hcd.Init.dma_enable = 0;
    s_hcd.Init.phy_itface = HCD_PHY_EMBEDDED;
    s_hcd.Init.Sof_enable = 0;
    s_hcd.Init.battery_charging_enable = 0;         /* 0: USB_CoreInit switches the transceiver on / 0：USB_CoreInit 打开收发器 */
    s_hcd.Init.vbus_sensing_enable = 0;
    if (HAL_HCD_Init(&s_hcd) != HAL_OK) LOGE("usbh", "HAL_HCD_Init failed");
    (void)USB_InitFSLSPClkSel(s_hcd.Instance, HCFG_48_MHZ);
    USB_MASK_INTERRUPT(s_hcd.Instance, USB_OTG_GINTMSK_SOFM);
    s_clk_low = 0;

    HAL_NVIC_SetPriority(OTG_FS_IRQn, IRQ_PRIO, 0);
    HAL_NVIC_ClearPendingIRQ(OTG_FS_IRQn);          /* nothing left over from the other role / 不留另一角色遗留的中断 */
    s_phase = PH_ON;
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
    (void)HAL_HCD_Start(&s_hcd);
}

/* Everything off: transfers stopped, HAL_HCD_Stop (USB_StopHost: FIFOs
 * flushed, channels halted), port power bit off (USB_DriveVbus, core layer:
 * no HAL_HCD call for it), then the RCC reset puts every OTG register back
 * to reset (transceiver off) and the clock goes off.
 * 全部关闭：停止传输，HAL_HCD_Stop（USB_StopHost：清空 FIFO、停止各通道），
 * 关闭端口电源位（USB_DriveVbus，内核层：HAL_HCD 没有对应函数），然后 RCC 复位
 * 把所有 OTG 寄存器恢复为复位值（关闭收发器），最后关闭时钟。 */
void usbh_stop(void)
{
    if (s_phase == PH_OFF) return;
    usbh_xfer_abort();
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    if (s_phase == PH_ON) {
        (void)HAL_HCD_Stop(&s_hcd);
        (void)USB_DriveVbus(s_hcd.Instance, 0u);
    }
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();
    __HAL_RCC_USB_OTG_FS_CLK_DISABLE();
    usb_pins(0);
    s_phase = PH_OFF;
    s_port = P_WAIT;
    s_conn = s_port_en = s_clk_low = 0;
    LOGI("usbh", "host mode off");
}

int usbh_running(void)      { return s_phase != PH_OFF; }
int usbh_device_ready(void) { return s_phase == PH_ON && s_port == P_READY; }
int usbh_low_speed(void)    { return s_low; }
uint32_t usbh_errors(void)  { return s_errors; }

/* ------------------------------------------------------------ port */
static void port_reset_start(uint32_t now)
{
    port_reset_bit(1);                              /* SE0 on the bus / 总线上输出 SE0 */
    s_rst_low = s_clk_low;                          /* the PHY clock this reset runs with / 本次复位所用的 PHY 时钟 */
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
    int connected = s_conn;

    if (!connected && s_port != P_WAIT) {           /* unplugged at any stage / 任意阶段被拔出 */
        int was_ready = s_port == P_READY;
        usbh_xfer_abort();
        if (s_port == P_RESET) port_reset_bit(0);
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
            port_reset_bit(0);
            s_t_port = now;
            s_port = P_ENABLE;
        }
        break;
    case P_ENABLE:
        if (s_port_en) {
            s_low = HAL_HCD_GetCurrentSpeed(&s_hcd) == HCD_DEVICE_SPEED_LOW;   /* HPRT.PSPD: 1 full, 2 low / 1 全速，2 低速 */
            if (s_low != s_rst_low) {
                /* PHY clock must match the device speed; the HAL has just
                 * changed it, and that needs a new port reset (RM0090
                 * 34.17.2 step 11)
                 * PHY 时钟必须与设备速度匹配；HAL 刚刚修改了它，这需要重新
                 * 复位端口（RM0090 34.17.2 step 11） */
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
