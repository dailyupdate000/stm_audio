/*
 * bt_module.c -- see bt_module.h and docs/bt_module.md.
 *
 * Structure
 *
 *   UART RX (DMA, circular) --> rx_byte() --> line assembler --> on_line()
 *                                   |                             |
 *                                   +-- "+GATTDATA=<n>," : the next n bytes
 *                                       are raw remote-app data -> remote decoder
 *
 *   on_line():  "OK" / "ERRnnn"  -> finishes the command in flight
 *               "+XXX=..."       -> state update, events to the application
 *
 *   command queue --> one command in flight --> UART TX (interrupt ring)
 *
 * Nothing here blocks: bt_poll() is called from the main loop every pass.
 *
 * bt_module.c —— 见 bt_module.h 与 docs/bt_module.md。
 * 结构：UART 接收（DMA，循环模式）-> rx_byte() -> 行组装器 -> on_line()；遇到
 * "+GATTDATA=<n>," 时，接下来的 n 个字节是遥控 App 的原始数据，交给遥控解码器。
 * on_line() 中，"OK" / "ERRnnn" 结束当前正在执行的命令；"+XXX=..." 更新状态并向
 * 应用发送事件。命令队列 -> 同一时间只有一条命令在执行 -> UART 发送（中断驱动的
 * 环形缓冲区）。
 * 这里没有任何阻塞操作：主循环每一轮都会调用 bt_poll()。
 *
 * Headset keys. The FSC-BT1036 AT manual (release 6.2) documents no event
 * for "the headset pressed play/pause" in transmit (A2DP source) mode. What
 * it does document is the state the key causes:
 *   music: the stream is paused or resumed  ("+PLAYSTAT=2/1", "+A2DPSTAT=4/5")
 *   voice: the voice link is closed          ("+HFPAUDIO=0")
 * A change we did not ask for (no AT+AUDROUTE from us in the last 1.5 s) is
 * therefore reported as a key press: AVRC_KEY_PLAY/PAUSE or HFP_KEY_HANGUP.
 * The app's click detector turns two presses into a double click = STOP.
 * If a module firmware reports keys with its own event, add the line to
 * k_key_lines[] below; "bt log on" prints every line the module sends.
 * (docs/bt_module.md, "Headset keys", and the bring-up checklist.)
 * 耳机按键。FSC-BT1036 AT 手册（release 6.2）在发射（A2DP source）模式下没有
 * 记录"耳机按下了播放/暂停"的事件。它记录的是按键造成的状态：
 *   音乐：音频流被暂停或恢复（"+PLAYSTAT=2/1"，"+A2DPSTAT=4/5"）
 *   语音：语音链路被关闭（"+HFPAUDIO=0"）
 * 因此，不是我们请求的变化（最近 1.5 s 内我们没有发送 AT+AUDROUTE）就被报告为
 * 一次按键：AVRC_KEY_PLAY/PAUSE 或 HFP_KEY_HANGUP。应用的点击检测器会把两次按键
 * 识别为双击 = STOP。如果某个模块固件用自己的事件报告按键，请把该行加入下面的
 * k_key_lines[]；"bt log on" 会打印模块发送的每一行。
 * （见 docs/bt_module.md 的 "Headset keys" 一节以及调试上电检查清单。）
 *
 * Hardware (pins in board.h):
 *   USART2 115200 8N1: PA2 TX -> module RX, PA3 RX <- module TX (AF7);
 *   RTS/CTS on PA1/PA0 only on the PCB (BT_FLOW_CONTROL; PA0 is the user
 *   button on DISC1). Module RESET: PC0 (PCB) / PD8 (DISC1), low = reset.
 *   All on the STM32Cube HAL (stm32f4xx_hal_uart.c, stm32f4xx_hal_dma.c).
 *   RX: HAL_UART_Receive_DMA, DMA1 Stream5 Channel4, circular, into a 1 KiB
 *       buffer; bt_poll() reads up to the DMA write position (from NDTR,
 *       __HAL_DMA_GET_COUNTER). The DMA interrupt (prio 5) is only there for
 *       the HAL (half/complete callbacks, end of an abort). A UART error
 *       (overrun, framing, noise) makes the HAL stop the DMA; bt_poll() then
 *       restarts the reception (rx_restart).
 *   TX: software ring, sent in contiguous chunks by HAL_UART_Transmit_IT
 *       (TXE interrupt in USART2_IRQHandler, prio 5); the Tx-complete
 *       callback starts the next chunk.
 * 硬件（引脚见 board.h）：
 *   USART2 115200 8N1：PA2 TX -> 模块 RX，PA3 RX <- 模块 TX（AF7）；
 *   RTS/CTS 位于 PA1/PA0，仅 PCB 上使用（BT_FLOW_CONTROL；DISC1 上 PA0 是用户
 *   按键）。模块 RESET：PC0（PCB）/ PD8（DISC1），低电平 = 复位。
 *   全部基于 STM32Cube HAL（stm32f4xx_hal_uart.c、stm32f4xx_hal_dma.c）。
 *   RX：HAL_UART_Receive_DMA，DMA1 Stream5 Channel4，循环模式，写入 1 KiB
 *       缓冲区；bt_poll() 读取到 DMA 写入位置为止（由 NDTR 得出，
 *       __HAL_DMA_GET_COUNTER）。DMA 中断（优先级 5）只是为 HAL 服务（半传输/
 *       传输完成回调、中止结束）。UART 错误（溢出、帧错误、噪声）会使 HAL 停止
 *       DMA；随后由 bt_poll() 重新启动接收（rx_restart）。
 *   TX：软件环形缓冲区，由 HAL_UART_Transmit_IT 按连续段发送（USART2_IRQHandler
 *       中的 TXE 中断，优先级 5）；发送完成回调启动下一段。
 *
 * HINT: at 115200 baud the 1 KiB RX ring fills in ~90 ms. If the main loop
 * stalls longer than that (e.g. a long SD operation), unread bytes are
 * overwritten and lines arrive garbled. "bt log on" shows every line.
 * 提示：115200 波特率下 1 KiB 的接收环形缓冲区约 90 ms 就会填满。如果主循环停顿
 * 超过这个时间（例如一次很长的 SD 操作），未读字节会被覆盖，收到的行会错乱。
 * "bt log on" 会显示每一行。
 * HINT: module never answers ("no answer to 'AT+VER'"): check that the reset
 * pin goes high, the baud rate, TX/RX crossing, and with flow control that
 * the module's RTS (our CTS, PA0) is not stuck high.
 * The console command "bt bridge" connects the PC directly to the module
 * UART, e.g. for Feasycom's PC tools.
 * 提示：模块始终不应答（"no answer to 'AT+VER'"）：检查复位引脚是否变为高电平、
 * 波特率、TX/RX 是否交叉连接，以及使用流控时模块的 RTS（即我们的 CTS，PA0）是否
 * 卡在高电平。控制台命令 "bt bridge" 可把 PC 直接连到模块 UART，例如用于
 * Feasycom 的 PC 工具。
 */
#include "bt_module.h"
#include "platform.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(HOST_BUILD)
  static uint32_t s_test_now;
  static uint32_t now_ms(void) { return s_test_now; }
  #define BTLOG(...)  ((void)0)
  #define BTERR(...)  ((void)0)
#else
  #include "board.h"
  #include "systime.h"
  #include "debug.h"
  static uint32_t now_ms(void) { return millis(); }
  #define BTLOG(...)  LOGI("bt", __VA_ARGS__)
  #define BTERR(...)  LOGE("bt", __VA_ARGS__)
#endif

/* ------------------------------------------------------------- tuning -- */
#define CMD_TIMEOUT_MS      2000u     /* no OK/ERR within this: give up on the command / 超过此时间仍无 OK/ERR：放弃该命令 */
#define REBOOT_WAIT_MS      2500u     /* after a setting that restarts the module      / 在会导致模块重启的设置之后 */
#define BOOT_WAIT_MS        1200u     /* after the reset pulse                         / 复位脉冲之后 */
#define ROUTE_OWN_MS        1500u     /* state changes this soon after our AT+AUDROUTE are ours / 在我们发出 AT+AUDROUTE 后这么短时间内的状态变化视为我们自己引起的 */
#define KEY_DEDUP_MS        250u      /* +PLAYSTAT and +A2DPSTAT for the same key press / 同一次按键产生的 +PLAYSTAT 与 +A2DPSTAT */
#define SCAN_TIMEOUT_MS     20000u
#define CONNECT_TIMEOUT_MS  15000u
#define HFP_CHECK_MS        2500u     /* after A2DP connects: connect HFP if the module did not / A2DP 连接后：若模块未自动连接 HFP，则由我们连接 */
#define PING_MS             10000u
#define DEAD_MS             25000u    /* nothing received: reset the module            / 长时间未收到任何数据：复位模块 */
#define MAX_CFG_TRIES       3u

/* ------------------------------------------------------------- buffers -- */
#define RX_SIZE   1024u               /* DMA ring, power of two                         / DMA 环形缓冲区，大小为 2 的幂 */
#define TX_SIZE   512u                /* UART TX ring (a full ring just waits briefly)  / UART 发送环形缓冲区（满时只需短暂等待） */
#define Q_SIZE    1024u               /* command queue (flags byte + text + NUL each)   / 命令队列（每条：标志字节 + 文本 + NUL） */
#define LINE_MAX  128u                /* longest event line we keep (longer: truncated) / 保留的最长事件行（更长的会被截断） */
#define CMD_MAX   (16u + REMOTE_MAX_LINE)   /* "AT+GATTSEND=nnn," + message            / "AT+GATTSEND=nnn," + 消息 */

/* command flags (first byte of each queue record)
 * 命令标志（每条队列记录的第一个字节） */
#define CF_REBOOT   0x01u             /* the module restarts after this command         / 该命令执行后模块会重启 */
#define CF_READY    0x02u             /* last configuration command: we are ready       / 最后一条配置命令：完成后即就绪 */
#define CF_REMOTE   0x04u             /* data for the phone: drop if it disconnected    / 发给手机的数据：手机已断开则丢弃 */
#define CF_ROUTE    0x08u             /* AT+AUDROUTE: remember when it was sent         / AT+AUDROUTE：记录发送时间 */
#define CF_CHECK    0x10u             /* configuration query, see cfg_* below           / 配置查询，见下面的 cfg_* */
#define CF_BASE     0x80u             /* always set, so the flags byte is never 0       / 始终置位，使标志字节永不为 0 */

/* --------------------------------------------------------------- state -- */
#if !defined(HOST_BUILD)
static uint8_t  s_tx[TX_SIZE];
static volatile uint32_t s_tx_head, s_tx_tail;
static volatile uint32_t s_tx_len;              /* chunk in flight in the HAL, 0 = idle / HAL 正在发送的段长，0 = 空闲 */
#endif
static AB_CCM uint8_t s_q[Q_SIZE];              /* CPU only: core-coupled RAM / 仅 CPU 访问：内核耦合 RAM（CCM） */
static uint32_t s_q_head, s_q_tail, s_q_drops;

static char     s_cur[CMD_MAX];                 /* command in flight            / 正在执行的命令 */
static uint8_t  s_cur_flags;
static uint8_t  s_busy;                         /* waiting for OK / ERR         / 等待 OK / ERR */
static uint32_t s_cur_t, s_hold_until;

static char     s_line[LINE_MAX];
static uint32_t s_line_n;
static uint32_t s_raw_left;                     /* +GATTDATA payload bytes still to come / 尚未收到的 +GATTDATA 负载字节数 */
static uint8_t  s_raw_gatt;
static struct remote_decoder s_dec;

static char     s_name[32];
static char     s_ver[40];
static uint8_t  s_ready, s_log;
static uint32_t s_errors, s_last_rx, s_boot_at, s_last_ping;
static uint8_t  s_booting, s_cfg_tries;
static uint8_t  s_check;                        /* index into k_checks during config / 配置过程中 k_checks 的索引 */
static int32_t  s_check_seen;

/* Bluetooth state as reported by the module
 * 模块报告的蓝牙状态 */
static uint8_t  s_a2dp, s_hfp, s_hfp_audio, s_avrcp, s_gatt, s_audmode;
static uint8_t  s_mode_want = LINK_MODE_A2DP;
static uint8_t  s_scanning, s_connecting;
static uint32_t s_scan_t, s_connect_t, s_route_t, s_a2dp_up_t, s_key_t;
static uint8_t  s_hfp_checked, s_reopen_voice;
static uint32_t s_reopen_at;
static char     s_peer_mac[13];
static char     s_peer_name[BT_NAME_MAX];
static char     s_best_mac[13];
static int      s_best_rssi;
static struct link_bt_state s_reported;
static uint8_t  s_have_reported;

static bt_event_fn s_handler;
static const char *s_last_tx_text = "";

/* Event lines that mean "headset key" on some module firmware. Empty in the
 * documented firmware (see the comment at the top); add entries here after
 * checking with "bt log on".
 * 在某些模块固件上表示"耳机按键"的事件行。文档中描述的固件里此表为空（见文件
 * 开头的注释）；用 "bt log on" 确认后再在这里添加条目。 */
static const struct { const char *line; uint8_t is_hfp, key; } k_key_lines[] = {
    { 0, 0, 0 }
};

/* Persistent module settings checked at start-up: query, expected value, and
 * the command that sets it. If a value differs it is set and the module is
 * restarted, then the whole configuration runs again (at most MAX_CFG_TRIES).
 * 启动时检查的模块持久化设置：查询命令、期望值以及设置它的命令。若值不同，则
 * 进行设置并重启模块，然后重新执行整个配置流程（最多 MAX_CFG_TRIES 次）。 */
static const struct { const char *query, *key; int32_t want; const char *set; } k_checks[] = {
    { "AT+PROFILE", "+PROFILE=", (int32_t)BT_PROFILE, "AT+PROFILE=339" },   /* restarts by itself / 会自行重启 */
    { "AT+I2SCFG",  "+I2SCFG=",  3,                   "AT+I2SCFG=3" },      /* I2S slave, 48 kHz, 16 bit / I2S 从机，48 kHz，16 位 */
};

#define N_CHECKS ((uint8_t)(sizeof k_checks / sizeof k_checks[0]))

/* ======================================================= small helpers == */
static void emit(uint8_t type, const void *p, uint8_t len)
{
    if (s_handler) s_handler(type, (const uint8_t *)p, len);
}

static int starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

/* integer after "KEY=", or -1
 * "KEY=" 之后的整数，没有则返回 -1 */
static int32_t value_after(const char *line, const char *key)
{
    if (!starts(line, key)) return -1;
    const char *p = line + strlen(key);
    if (*p < '0' || *p > '9') return -1;
    return (int32_t)strtol(p, 0, 10);
}

/* n-th comma separated field after '=' (0-based) into out[cap]
 * 把 '=' 之后第 n 个（从 0 开始）逗号分隔的字段复制到 out[cap] */
static int field(const char *line, int n, char *out, size_t cap)
{
    const char *p = strchr(line, '=');
    if (!p) return 0;
    p++;
    while (n-- > 0) { p = strchr(p, ','); if (!p) return 0; p++; }
    size_t i = 0;
    while (*p && *p != ',' && i + 1u < cap) out[i++] = *p++;
    out[i] = 0;
    return 1;
}

static void mac_to_bda(const char *mac, uint8_t bda[6])
{
    for (int i = 0; i < 6; i++) {
        int hi = remote_hex_value(mac[2 * i]), lo = hi < 0 ? -1 : remote_hex_value(mac[2 * i + 1]);
        bda[i] = (uint8_t)(hi < 0 || lo < 0 ? 0 : hi * 16 + lo);
    }
}

/* ===================================================== UART (hardware) == */
#if !defined(HOST_BUILD)
/* RM0090 30.6.6: CTSE = the USART stops sending while CTS (module RTS) is
 * high; RTSE = our RTS goes high while our receive register is full.
 * HAL: UART_InitTypeDef.HwFlowCtl = UART_HWCONTROL_RTS_CTS sets both bits.
 * RM0090 30.6.6：CTSE = CTS（模块的 RTS）为高电平时 USART 停止发送；
 * RTSE = 我们的接收寄存器满时我们的 RTS 变为高电平。
 * HAL：UART_InitTypeDef.HwFlowCtl = UART_HWCONTROL_RTS_CTS 会同时设置这两位。 */
#if BT_FLOW_CONTROL
  #define BT_HWFLOW UART_HWCONTROL_RTS_CTS
#else
  #define BT_HWFLOW UART_HWCONTROL_NONE
#endif

static UART_HandleTypeDef s_uart;               /* USART2 / USART2 */
static DMA_HandleTypeDef  s_dma_rx;             /* DMA1 Stream5 Channel4, USART2_RX / DMA1 Stream5 Channel4，USART2_RX */
static uint8_t s_rx[RX_SIZE];                   /* DMA target: must be in SRAM / DMA 目标：必须位于 SRAM */
static uint32_t s_rx_tail;
static volatile uint8_t s_rx_restart;           /* set by uart_error: DMA stopped, restart it / 由 uart_error 置位：DMA 已停止，需重新启动 */

/* Mask the two interrupts that use the HAL handles, so main-loop HAL calls
 * never interleave with the callbacks. Only these two: audio interrupts
 * are not delayed.
 * 屏蔽使用这两个 HAL 句柄的两个中断，使主循环中的 HAL 调用绝不会与回调交错。
 * 只屏蔽这两个：音频中断不会被延迟。 */
static void hal_lock(void)   { HAL_NVIC_DisableIRQ(USART2_IRQn); HAL_NVIC_DisableIRQ(DMA1_Stream5_IRQn); }
static void hal_unlock(void) { HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn); HAL_NVIC_EnableIRQ(USART2_IRQn); }

/* Start sending the next contiguous part of the TX ring if the HAL is idle.
 * Runs in the USART2 interrupt (tx_done) or in the main loop inside
 * hal_lock(). tail moves only when the chunk is complete, so uart_write()
 * never overwrites bytes the HAL is still reading.
 * 如果 HAL 空闲，则开始发送 TX 环形缓冲区中下一段连续数据。它在 USART2 中断中
 * （tx_done）运行，或在主循环中于 hal_lock() 内运行。只有整段发完才推进 tail，
 * 因此 uart_write() 绝不会覆盖 HAL 仍在读取的字节。 */
static void tx_kick(void)
{
    if (s_tx_len != 0u) return;                          /* chunk in flight / 有一段正在发送 */
    uint32_t head = s_tx_head, tail = s_tx_tail;
    if (head == tail) return;                            /* ring empty / 环形缓冲区为空 */
    uint32_t n = (head > tail ? head : TX_SIZE) - tail;  /* up to head or the array end / 到 head 或数组末尾为止 */
    s_tx_len = n;
    /* stm32f4xx_hal_uart.c, HAL_UART_Transmit_IT: one byte per TXE
     * interrupt, TxCpltCallback after TC of the last byte. With CTSE the
     * USART itself holds a byte back while CTS is high.
     * stm32f4xx_hal_uart.c，HAL_UART_Transmit_IT：每次 TXE 中断发送一个字节，
     * 最后一个字节的 TC 之后调用 TxCpltCallback。启用 CTSE 时，CTS 为高电平期间
     * 由 USART 自己暂缓发送。 */
    if (HAL_UART_Transmit_IT(&s_uart, &s_tx[tail], (uint16_t)n) != HAL_OK) s_tx_len = 0;
}

/* HAL Tx-complete callback (USART2 interrupt): chunk sent, next one.
 * HAL 发送完成回调（USART2 中断）：这一段已发完，发送下一段。 */
static void tx_done(UART_HandleTypeDef *h)
{
    (void)h;
    s_tx_tail = (s_tx_tail + s_tx_len) % TX_SIZE;
    s_tx_len = 0;
    tx_kick();
}

/* HAL error callback (USART2 or DMA1 Stream5 interrupt).
 * stm32f4xx_hal_uart.c, HAL_UART_IRQHandler: in DMA reception every error
 * (ORE, FE, NE) is "blocking": the HAL clears DMAR and EIE, sets RxState =
 * READY and aborts the stream with HAL_DMA_Abort_IT; this callback runs
 * when the abort is complete (UART_DMAAbortOnError). A DMA transfer error
 * ends the same way (UART_DMAError). The old code just cleared ORE and the
 * DMA kept running; here bt_poll() first reads the bytes the DMA had
 * already stored, then restarts the reception (rx_restart), so nothing
 * already received is lost. Until then, the byte in DR holds RXNE: with
 * RTS/CTS (PCB) our RTS stays high and the module waits; without flow
 * control (Discovery) bytes arriving in that gap are lost, as with any
 * overrun.
 * HAL 错误回调（USART2 或 DMA1 Stream5 中断）。stm32f4xx_hal_uart.c，
 * HAL_UART_IRQHandler：DMA 接收时每种错误（ORE、FE、NE）都是"阻塞性"的：HAL
 * 清除 DMAR 和 EIE，置 RxState = READY，并用 HAL_DMA_Abort_IT 中止 stream；
 * 中止完成后调用本回调（UART_DMAAbortOnError）。DMA 传输错误也以同样方式结束
 * （UART_DMAError）。旧代码只是清除 ORE，DMA 继续运行；这里由 bt_poll() 先读出
 * DMA 已存入的字节，再重新启动接收（rx_restart），因此已收到的数据不会丢失。
 * 在此之前，DR 中的字节使 RXNE 保持置位：有 RTS/CTS（PCB）时我们的 RTS 保持
 * 高电平，模块会等待；没有流控（Discovery）时，这段间隙中到达的字节会丢失，
 * 与任何溢出一样。 */
static void uart_error(UART_HandleTypeDef *h)
{
    if (h->RxState == HAL_UART_STATE_READY) s_rx_restart = 1;
}

/* (Re)start the circular DMA reception at s_rx[0]. Main loop only.
 * stm32f4xx_hal_uart.c, HAL_UART_Receive_DMA / UART_Start_Receive_DMA:
 * HAL_DMA_Start_IT (TC, HT, TE, DME interrupts), clears ORE, sets EIE and
 * DMAR. In circular mode the stream reloads NDTR and never stops by itself
 * (UART_DMAReceiveCplt keeps RxState BUSY).
 * 在 s_rx[0] 处（重新）启动循环 DMA 接收。仅限主循环调用。
 * stm32f4xx_hal_uart.c，HAL_UART_Receive_DMA / UART_Start_Receive_DMA：
 * HAL_DMA_Start_IT（TC、HT、TE、DME 中断），清除 ORE，设置 EIE 和 DMAR。循环
 * 模式下 stream 会重新装载 NDTR，自己永远不会停止（UART_DMAReceiveCplt 保持
 * RxState 为 BUSY）。 */
static void rx_start(void)
{
    hal_lock();
    s_rx_restart = 0;
    s_rx_tail = 0;
    (void)HAL_UART_Receive_DMA(&s_uart, s_rx, (uint16_t)RX_SIZE);
    hal_unlock();
}

/* USART2 + RX DMA setup. USART2 is on APB1 (42 MHz), 16x oversampling.
 * stm32f4xx_hal_uart.c, UART_SetConfig computes BRR from
 * HAL_RCC_GetPCLK1Freq(): 42e6 / 115200 = 22.79 -> 22 + 12/16 (BRR 364,
 * 0.17 % error; the old rounded divisor was 365, 0.1 %). Both are far
 * inside the UART tolerance.
 * 配置 USART2 + 接收 DMA。USART2 位于 APB1（42 MHz），16 倍过采样。
 * stm32f4xx_hal_uart.c 的 UART_SetConfig 由 HAL_RCC_GetPCLK1Freq() 计算 BRR：
 * 42e6 / 115200 = 22.79 -> 22 + 12/16（BRR 364，误差 0.17 %；旧代码四舍五入的
 * 分频值为 365，误差 0.1 %）。两者都远在 UART 容差之内。 */
static void uart_init(void)
{
    if (s_uart.Instance != NULL) {
        /* Again (bt_poll -> bt_init after DEAD_MS): stop the running
         * transfers first (stm32f4xx_hal_uart.c, HAL_UART_Abort: TX IT and
         * RX DMA, blocking), otherwise HAL_UART_Receive_DMA below would find
         * RxState BUSY. The two interrupts stay masked until the end of this
         * function. Unsent TX bytes are dropped: the module is reset next.
         * 再次调用（DEAD_MS 后 bt_poll -> bt_init）：先停止正在进行的传输
         * （stm32f4xx_hal_uart.c，HAL_UART_Abort：TX 中断与 RX DMA，阻塞方式），
         * 否则下面的 HAL_UART_Receive_DMA 会发现 RxState 为 BUSY。两个中断保持
         * 屏蔽，直到本函数结束。未发送的 TX 字节被丢弃：接下来模块会被复位。 */
        hal_lock();
        (void)HAL_UART_Abort(&s_uart);
        s_tx_len = 0;
        s_tx_tail = s_tx_head;
    }
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    GPIO_InitTypeDef io = {0};
    io.Mode      = GPIO_MODE_AF_PP;
    io.Alternate = GPIO_AF7_USART2;
    io.Pin   = AB_GPIO_MASK(PIN_BT_TX);
    io.Pull  = GPIO_NOPULL;
    io.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_BT_TX), &io);
    io.Pin   = AB_GPIO_MASK(PIN_BT_RX);
    io.Pull  = GPIO_PULLUP;
    io.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_BT_RX), &io);
#if BT_FLOW_CONTROL
    io.Pin   = AB_GPIO_MASK(PIN_BT_CTS);
    io.Pull  = GPIO_PULLDOWN;                    /* pulled low (= "send") if the module does not drive it / 模块不驱动时被下拉为低电平（= "可以发送"） */
    io.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_BT_CTS), &io);
    io.Pin   = AB_GPIO_MASK(PIN_BT_RTS);
    io.Pull  = GPIO_NOPULL;
    io.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_BT_RTS), &io);
#endif

    /* USART2_RX: DMA1 Stream5 Channel4 (RM0090 table 42). Medium priority
     * (below the I2S streams), byte-sized, peripheral -> memory, circular,
     * direct mode (no FIFO).
     * USART2_RX：DMA1 Stream5 Channel4（RM0090 表 42）。中等优先级（低于 I2S 的
     * stream），按字节传输，外设 -> 内存，循环模式，直接模式（不用 FIFO）。 */
    s_dma_rx.Instance                 = DMA1_Stream5;
    s_dma_rx.Init.Channel             = DMA_CHANNEL_4;
    s_dma_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    s_dma_rx.Init.PeriphInc           = DMA_PINC_DISABLE;
    s_dma_rx.Init.MemInc              = DMA_MINC_ENABLE;
    s_dma_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    s_dma_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    s_dma_rx.Init.Mode                = DMA_CIRCULAR;
    s_dma_rx.Init.Priority            = DMA_PRIORITY_MEDIUM;
    s_dma_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    (void)HAL_DMA_Init(&s_dma_rx);               /* also disables the stream and clears its flags / 同时关闭该 stream 并清除其标志 */

    s_uart.Instance          = USART2;
    s_uart.Init.BaudRate     = BT_UART_BAUD;
    s_uart.Init.WordLength   = UART_WORDLENGTH_8B;
    s_uart.Init.StopBits     = UART_STOPBITS_1;
    s_uart.Init.Parity       = UART_PARITY_NONE;
    s_uart.Init.Mode         = UART_MODE_TX_RX;
    s_uart.Init.HwFlowCtl    = BT_HWFLOW;
    s_uart.Init.OverSampling = UART_OVERSAMPLING_16;
    (void)HAL_UART_Init(&s_uart);                /* MSP = the HAL's empty weak default / MSP = HAL 的空弱定义 */
    __HAL_LINKDMA(&s_uart, hdmarx, s_dma_rx);
    /* USE_HAL_UART_REGISTER_CALLBACKS = 1: per-handle callbacks, registered
     * after HAL_UART_Init (it resets them to the weak defaults).
     * USE_HAL_UART_REGISTER_CALLBACKS = 1：每个句柄单独注册回调，必须在
     * HAL_UART_Init 之后注册（它会把回调重置为弱定义的默认函数）。 */
    HAL_UART_RegisterCallback(&s_uart, HAL_UART_TX_COMPLETE_CB_ID, tx_done);
    HAL_UART_RegisterCallback(&s_uart, HAL_UART_ERROR_CB_ID, uart_error);

    HAL_NVIC_SetPriority(USART2_IRQn, 5, 0);
    HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 5, 0);   /* same level as USART2: the two never preempt each other / 与 USART2 同级：两者互不抢占 */
    HAL_NVIC_EnableIRQ(USART2_IRQn);
    HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);
    rx_start();
}

/* USART2 interrupt: the HAL handler sends the TX chunk (TXE/TC) and handles
 * receive errors (EIE).
 * USART2 中断：HAL 处理函数发送 TX 段（TXE/TC）并处理接收错误（EIE）。 */
void USART2_IRQHandler(void)
{
    HAL_UART_IRQHandler(&s_uart);
}

/* DMA1 Stream5 interrupt (USART2_RX): half/complete of the circular ring
 * (nothing to do, bt_poll reads NDTR) and the end of an abort after an error.
 * DMA1 Stream5 中断（USART2_RX）：循环缓冲区的半传输/传输完成（无需处理，
 * bt_poll 读取 NDTR），以及错误后中止的结束。 */
void DMA1_Stream5_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&s_dma_rx);
}

static void module_reset_pulse(void)
{
    /* low first, then output: the pin goes straight to "reset"
     * 先写低电平再设为输出：引脚直接进入"复位"状态 */
    HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_BT_RESET), AB_GPIO_MASK(PIN_BT_RESET), GPIO_PIN_RESET);
    GPIO_InitTypeDef io = {0};
    io.Pin   = AB_GPIO_MASK(PIN_BT_RESET);
    io.Mode  = GPIO_MODE_OUTPUT_PP;
    io.Pull  = GPIO_NOPULL;
    io.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_BT_RESET), &io);
    delay_ms(20);                                /* datasheet: low for more than 15 ms / 数据手册：低电平需超过 15 ms */
    HAL_GPIO_WritePin(AB_GPIO_PORT(PIN_BT_RESET), AB_GPIO_MASK(PIN_BT_RESET), GPIO_PIN_SET);
}
#endif

/* Copy bytes into the TX ring and start the HAL transfer. Main loop only:
 * if the ring is full it busy-waits for the interrupt to send a chunk (so
 * never call from an ISR).
 * 把字节复制到发送环形缓冲区并启动 HAL 传输。仅限主循环调用：缓冲区满时会忙等待
 * 中断发完一段（因此绝不能在中断中调用）。 */
static void uart_write(const char *s, uint32_t n)
{
#if defined(HOST_BUILD)
    (void)s; (void)n;
#else
    for (uint32_t i = 0; i < n; i++) {
        uint32_t next = (s_tx_head + 1u) % TX_SIZE;
        while (next == s_tx_tail) { hal_lock(); tx_kick(); hal_unlock(); }   /* full: wait for the ISR / 已满：等待中断服务程序 */
        s_tx[s_tx_head] = (uint8_t)s[i];
        s_tx_head = next;
    }
    hal_lock();
    tx_kick();
    hal_unlock();
#endif
}

/* ======================================================= command queue == */
/* Command queue: a byte ring of records [flags | CF_BASE][text...][NUL].
 * Commands are sent strictly one at a time: the next one leaves only after
 * "OK"/"ERR..." for the previous one (or CMD_TIMEOUT_MS).
 * 命令队列：由记录组成的字节环形缓冲区，每条记录为 [flags | CF_BASE][text...][NUL]。
 * 命令严格逐条发送：只有上一条收到 "OK"/"ERR..."（或超过 CMD_TIMEOUT_MS）之后，
 * 下一条才会发出。 */
static uint32_t q_free(void) { return Q_SIZE - 1u - (s_q_head + Q_SIZE - s_q_tail) % Q_SIZE; }

static int queue_cmd(uint8_t flags, const char *text)
{
    uint32_t n = (uint32_t)strlen(text);
    if (n == 0 || n >= CMD_MAX || n + 2u > q_free()) { s_q_drops++; return -1; }
    s_q[s_q_head] = (uint8_t)(flags | CF_BASE);
    s_q_head = (s_q_head + 1u) % Q_SIZE;
    for (uint32_t i = 0; i <= n; i++) {          /* including the NUL / 包括 NUL */
        s_q[s_q_head] = (uint8_t)text[i];
        s_q_head = (s_q_head + 1u) % Q_SIZE;
    }
    return 0;
}

static void queue_clear(void) { s_q_head = s_q_tail = 0; s_busy = 0; }

/* Start the next queued command if none is in flight and no reboot hold-off
 * (s_hold_until) is active. Called once per bt_poll().
 * 若没有命令正在执行且重启等待期（s_hold_until）未生效，则发送队列中的下一条
 * 命令。每次 bt_poll() 调用一次。 */
static void send_next(void)
{
    uint32_t now = now_ms();
    if (s_busy || s_q_tail == s_q_head || (int32_t)(now - s_hold_until) < 0) return;
    s_cur_flags = s_q[s_q_tail];
    s_q_tail = (s_q_tail + 1u) % Q_SIZE;
    uint32_t i = 0;
    for (;;) {
        char c = (char)s_q[s_q_tail];
        s_q_tail = (s_q_tail + 1u) % Q_SIZE;
        if (!c) break;
        if (i + 1u < sizeof s_cur) s_cur[i++] = c;
    }
    s_cur[i] = 0;
    if ((s_cur_flags & CF_REMOTE) && s_gatt != 3u) return;      /* the phone left meanwhile / 手机在此期间已断开 */
    if (s_cur_flags & CF_ROUTE) s_route_t = now;
    s_busy = 1;
    s_cur_t = now;
    s_last_tx_text = s_cur;
    if (s_log) BTLOG("> %s", s_cur);
    uart_write(s_cur, i);
    uart_write("\r\n", 2u);
}

/* ======================================================= configuration == */
static void cfg_start(void);

static void cfg_rest(void)
{
    char b[48];
    queue_cmd(0, "AT+HFPSR=48000");          /* voice at 48 kHz on I2S too: one clock for everything / 语音在 I2S 上也用 48 kHz：所有功能共用一个时钟 */
    queue_cmd(0, "AT+HFPCFG=1");             /* reconnect after a drop; no echo cancel (practice wants the raw mic) / 断线后重连；不做回声消除（练习功能需要原始麦克风信号） */
    queue_cmd(0, "AT+AUTOCONN=0");           /* the STM32 decides when to connect (setting bt_auto_connect) / 由 STM32 决定何时连接（设置项 bt_auto_connect） */
    queue_cmd(0, "AT+TPMODE=0");             /* keep AT commands working while the phone is connected / 手机连接期间仍保持 AT 命令可用 */
    snprintf(b, sizeof b, "AT+NAME=%s,0", s_name);   queue_cmd(0, b);
    snprintf(b, sizeof b, "AT+LENAME=%s,0", s_name); queue_cmd(0, b);
    queue_cmd(0, "AT+A2DPSTAT");             /* sync our state with the module's / 把我们的状态与模块同步 */
    queue_cmd(0, "AT+HFPSTAT");
    queue_cmd(CF_READY, "AT+GATTSTAT");
}

static void cfg_next_check(void)
{
    if (s_check < N_CHECKS) { s_check_seen = -1; queue_cmd(CF_CHECK, k_checks[s_check].query); }
    else cfg_rest();
}

static void cfg_start(void)
{
    s_ready = 0;
    s_check = 0;
    queue_cmd(0, "AT+VER");
    cfg_next_check();
}

/* the CF_CHECK query finished: compare and go on
 * CF_CHECK 查询完成：比较结果并继续 */
static void cfg_check_done(void)
{
    if (s_check_seen != k_checks[s_check].want && s_cfg_tries < MAX_CFG_TRIES) {
        BTLOG("%s is %ld, setting %s", k_checks[s_check].query, (long)s_check_seen, k_checks[s_check].set);
        s_cfg_tries++;
        if (s_check == 0) queue_cmd(CF_REBOOT, k_checks[s_check].set);        /* PROFILE restarts by itself / PROFILE 会自行重启 */
        else { queue_cmd(0, k_checks[s_check].set); queue_cmd(CF_REBOOT, "AT+REBOOT"); }
        s_check = 0xFF;                                                     /* config restarts after the reboot / 重启后重新开始配置 */
        return;
    }
    s_check++;
    cfg_next_check();
}

/* ============================================================ state == */
static uint8_t compute_conn(void)
{
    if (s_scanning) return BT_SCANNING;
    if (s_hfp_audio) return BT_SCO_OPEN;
    if (s_a2dp == 5u) return BT_STREAMING;
    if (s_a2dp >= 3u || s_hfp >= 3u) return BT_CONNECTED;
    if (s_connecting || s_a2dp == 2u || s_hfp == 2u) return BT_CONNECTING;
    return BT_IDLE;
}

static void report_state(void)
{
    struct link_bt_state st;
    memset(&st, 0, sizeof st);
    st.conn = compute_conn();
    st.mode = s_audmode == 2u ? LINK_MODE_HFP : s_audmode == 1u || s_audmode >= 6u ? LINK_MODE_A2DP : LINK_MODE_OFF;
    if (s_peer_mac[0]) mac_to_bda(s_peer_mac, st.bda);
    st.rssi = (int8_t)(s_best_rssi < -127 ? 0 : s_best_rssi);
    memcpy(st.name, s_peer_name, sizeof st.name - 1u);
    if (s_have_reported && !memcmp(&st, &s_reported, sizeof st)) return;
    s_reported = st;
    s_have_reported = 1;
    emit(BT_EVT_STATE, &st, (uint8_t)sizeof st);
}

/* Ask the module for the audio route that matches the wanted mode.
 * 请求模块切换到与期望模式相符的音频路由。 */
static void apply_route(void)
{
    if (s_a2dp < 3u && s_hfp < 3u) return;                  /* nothing connected / 没有任何连接 */
    uint8_t want = s_mode_want == LINK_MODE_HFP ? 2u : s_mode_want == LINK_MODE_A2DP ? 1u : 0u;
    if (want == s_audmode) return;
    if (s_audmode != 0u && want != 0u) queue_cmd(CF_ROUTE, "AT+AUDROUTE=0");   /* the guide always starts from 0 / 指南中总是从 0 开始 */
    queue_cmd(CF_ROUTE, want == 2u ? "AT+AUDROUTE=2" : want == 1u ? "AT+AUDROUTE=1" : "AT+AUDROUTE=0");
    /* Remember what we asked for. "+AUDMODE=<n>" (sent by some firmware
     * versions, not listed in AT manual 6.2) overwrites it when it comes.
     * 记住我们请求的路由。"+AUDMODE=<n>"（部分固件版本会发送，AT 手册 6.2 中
     * 未列出）到来时会覆盖它。 */
    s_audmode = want;
}

static int route_is_ours(void) { return now_ms() - s_route_t < ROUTE_OWN_MS; }

static void key(uint8_t is_hfp, uint8_t code)
{
    uint32_t now = now_ms();
    if (now - s_key_t < KEY_DEDUP_MS) return;               /* +PLAYSTAT and +A2DPSTAT of one press / 同一次按键的 +PLAYSTAT 与 +A2DPSTAT */
    s_key_t = now;
    if (is_hfp) { emit(BT_EVT_HFP_KEY, &code, 1); }
    else { uint8_t p[2] = { code, 1 }; emit(BT_EVT_AVRC_KEY, p, 2); }   /* the app ends the press itself / 由应用自行结束这次按键 */
}

/* ======================================================== line parser == */
static void on_remote_message(void)
{
    if (s_dec.type == MSG_COMMAND && s_dec.len >= sizeof(struct link_remote_cmd)) {
        struct link_remote_cmd c;
        memcpy(&c, s_dec.payload, sizeof c);
        if (c.cmd > RC_NONE && c.cmd < RC_COUNT) emit(BT_EVT_REMOTE_CMD, &c, (uint8_t)sizeof c);
    } else if (s_dec.type == MSG_HELLO) {
        emit(BT_EVT_HELLO, 0, 0);
    }
}

static void on_scan_line(const char *line)
{
    char f[24];
    if (!strcmp(line, "+SCAN=E")) {                         /* scan finished / 扫描结束 */
        s_scanning = 0;
        uint8_t found = s_best_mac[0] != 0;
        if (found) {
            char b[32];
            snprintf(b, sizeof b, "AT+A2DPCONN=%s", s_best_mac);
            queue_cmd(0, b);                                /* HFP and AVRCP follow automatically / HFP 和 AVRCP 会自动跟随连接 */
            s_connecting = 1;
            s_connect_t = now_ms();
        }
        emit(BT_EVT_SCAN_DONE, &found, 1);
        return;
    }
    /* +SCAN=<idx>,<rssi>,<addr type>,<MAC>,<name>,<class of device>
     * 格式：序号、信号强度（RSSI）、地址类型、MAC、名称、设备类别（class of device） */
    int rssi = field(line, 1, f, sizeof f) ? atoi(f) : -127;
    char mac[16], cod[12];
    if (!field(line, 3, mac, sizeof mac) || strlen(mac) != 12u || !field(line, 5, cod, sizeof cod)) return;
    uint32_t c = (uint32_t)strtoul(cod, 0, 16);
    uint32_t major = (c >> 8) & 0x1Fu;                      /* Bluetooth assigned numbers: 4 = Audio/Video / 蓝牙分配号码（assigned numbers）：4 = 音频/视频 */
    if (major == 4u && rssi > s_best_rssi) {
        s_best_rssi = rssi;
        memcpy(s_best_mac, mac, 13);
        field(line, 4, s_peer_name, sizeof s_peer_name);
    }
}

static void on_line(const char *line)
{
    s_last_rx = now_ms();
    if (s_log) BTLOG("< %s", line);

    /* ---- answers to the command in flight / 对当前正在执行命令的应答 ---- */
    if (!strcmp(line, "OK") || starts(line, "ERR")) {
        if (!s_busy) return;
        s_busy = 0;
        if (line[0] == 'E') { s_errors++; BTERR("'%s' -> %s", s_cur, line); }
        if (s_cur_flags & CF_REBOOT) { s_hold_until = now_ms() + REBOOT_WAIT_MS; s_booting = 1; s_boot_at = s_hold_until; }
        if (s_cur_flags & CF_CHECK) cfg_check_done();
        if (s_cur_flags & CF_READY) {
            s_ready = 1;
            s_cfg_tries = 0;
            s_last_ping = now_ms();                         /* the state was just read / 状态刚刚读取过 */
            BTLOG("module ready: %s", s_ver[0] ? s_ver : "(no version)");
            emit(BT_EVT_READY, s_ver, (uint8_t)strlen(s_ver));
            apply_route();
        }
        return;
    }

    /* ---- values asked for by the configuration / 配置流程所查询的值 ---- */
    if (s_busy && (s_cur_flags & CF_CHECK) && s_check < N_CHECKS && starts(line, k_checks[s_check].key)) {
        s_check_seen = value_after(line, k_checks[s_check].key);
        return;
    }
    if (starts(line, "+VER=")) { strncpy(s_ver, line + 5, sizeof s_ver - 1u); return; }
    if (starts(line, "+PWRSTAT=1") && !s_booting) {     /* restarted on its own (brown-out, crash) / 模块自行重启了（欠压、崩溃） */
        BTERR("module restarted: configuring again");
        queue_clear();
        s_a2dp = s_hfp = s_hfp_audio = s_gatt = s_audmode = 0;
        s_ready = 0;
        s_booting = 1;                                  /* AT manual 4.1.1: no commands while it boots / AT 手册 4.1.1：启动期间不能发送命令 */
        s_boot_at = now_ms() + BOOT_WAIT_MS;
        report_state();
        return;
    }
    if (starts(line, "+SCAN=")) { on_scan_line(line); report_state(); return; }

    /* ---- connection states / 连接状态 ---- */
    int32_t v;
    if ((v = value_after(line, "+A2DPSTAT=")) >= 0) {
        uint8_t was = s_a2dp;
        s_a2dp = (uint8_t)v;
        if (v >= 3 && was < 3) { s_connecting = 0; s_a2dp_up_t = now_ms(); s_hfp_checked = 0; apply_route(); }
        if (was == 5u && v == 4 && s_mode_want == LINK_MODE_A2DP && !route_is_ours()) key(0, AVRC_KEY_PAUSE);
        if (was == 4u && v == 5 && !route_is_ours()) key(0, AVRC_KEY_PLAY);
        if (v < 3 && was >= 3) s_audmode = s_hfp >= 3u ? s_audmode : 0u;
    } else if ((v = value_after(line, "+HFPSTAT=")) >= 0) {
        s_hfp = (uint8_t)(v >= 3 ? 3 : v);                  /* 4..10 are call states: still "connected" / 4..10 是通话状态：仍算"已连接" */
        if (v >= 3) s_connecting = 0;
    } else if ((v = value_after(line, "+HFPAUDIO=")) >= 0) {
        uint8_t was = s_hfp_audio;
        s_hfp_audio = (uint8_t)(v != 0);
        if (was && !v && s_mode_want == LINK_MODE_HFP && !route_is_ours()) {
            key(1, HFP_KEY_HANGUP);                         /* headset button ended the "call" / 耳机按键结束了"通话" */
            s_reopen_voice = 1;                             /* practice still needs the mic / 练习仍需要麦克风 */
            s_reopen_at = now_ms() + 600u;
        }
    } else if ((v = value_after(line, "+AUDMODE=")) >= 0) {
        s_audmode = (uint8_t)v;
    } else if ((v = value_after(line, "+PLAYSTAT=")) >= 0) {
        if (!route_is_ours() && s_mode_want == LINK_MODE_A2DP && s_a2dp >= 3u) {
            if (v == 2) key(0, AVRC_KEY_PAUSE);
            else if (v == 1) key(0, AVRC_KEY_PLAY);
            else if (v == 0) key(0, AVRC_KEY_STOP);
        }
    } else if ((v = value_after(line, "+AVRCPSTAT=")) >= 0) {
        s_avrcp = (uint8_t)v;
    } else if ((v = value_after(line, "+GATTSTAT=")) >= 0) {
        uint8_t was = s_gatt == 3u;
        s_gatt = (uint8_t)v;
        uint8_t up = s_gatt == 3u;
        if (up != was) { remote_decoder_init(&s_dec); emit(BT_EVT_BLE_STATE, &up, 1); }
    } else if (starts(line, "+A2DPDEV=") || starts(line, "+HFPDEV=")) {
        char mac[16];
        if (field(line, 0, mac, sizeof mac) && strlen(mac) == 12u) memcpy(s_peer_mac, mac, 13);
        field(line, 1, s_peer_name, sizeof s_peer_name);
    } else {
        for (unsigned i = 0; k_key_lines[i].line; i++)
            if (!strcmp(line, k_key_lines[i].line)) { key(k_key_lines[i].is_hfp, k_key_lines[i].key); return; }
        if (!s_log && line[0] == '+') BTLOG("unhandled: %s", line);   /* for bring-up: see docs/bt_module.md / 用于调试上电：见 docs/bt_module.md */
        return;
    }
    report_state();
}

/* Line assembler, fed one received byte at a time. Lines end with "\r\n";
 * after a "+GATTDATA=<n>," / "+SPPDATA=<n>," header the next n bytes are raw
 * payload and are counted down in s_raw_left instead of being parsed.
 * 行组装器，每次送入一个收到的字节。行以 "\r\n" 结尾；在 "+GATTDATA=<n>," /
 * "+SPPDATA=<n>," 头之后，接下来的 n 个字节是原始负载，不做解析，而是在
 * s_raw_left 中递减计数。 */
static void rx_byte(char c)
{
    if (s_raw_left) {                                       /* +GATTDATA payload / +GATTDATA 负载 */
        s_raw_left--;
        if (s_raw_gatt && remote_decoder_feed(&s_dec, c)) on_remote_message();
        return;
    }
    if (c == '\n') {
        s_line[s_line_n < LINE_MAX ? s_line_n : LINE_MAX - 1u] = 0;
        if (s_line_n && s_line[s_line_n - 1u] == '\r') s_line[s_line_n - 1u] = 0;
        if (s_line[0]) on_line(s_line);
        s_line_n = 0;
        return;
    }
    if (s_line_n < LINE_MAX - 1u) s_line[s_line_n++] = c;
    else s_line_n = LINE_MAX - 1u;                          /* keep the start of an over-long line / 过长的行保留其开头部分 */
    /* "+GATTDATA=<len>," or "+SPPDATA=<len>,": the next <len> bytes are data,
     * which may contain any character, so they bypass the line assembler.
     * "+GATTDATA=<len>," 或 "+SPPDATA=<len>,"：接下来的 <len> 个字节是数据，可能
     * 包含任意字符，因此绕过行组装器。 */
    if (c == ',') {
        s_line[s_line_n] = 0;
        int gatt = starts(s_line, "+GATTDATA="), spp = starts(s_line, "+SPPDATA=");
        if (gatt || spp) {
            const char *num = strchr(s_line, '=') + 1;
            const char *comma = strchr(num, ',');
            if (comma == s_line + s_line_n - 1) {           /* this ',' ends the length field / 这个 ',' 结束了长度字段 */
                long n = strtol(num, 0, 10);
                if (n > 0 && n <= 1024) {
                    s_last_rx = now_ms();
                    s_raw_left = (uint32_t)n;
                    s_raw_gatt = (uint8_t)gatt;
                    s_line_n = 0;
                }
            }
        }
    }
}

/* ============================================================== API == */
/* Reset all state, set up the UART and pulse the module's RESET pin. Blocks
 * ~20 ms (reset pulse); configuration then runs in bt_poll() after BOOT_WAIT_MS.
 * Also called by bt_poll() when the module has been silent for DEAD_MS.
 * 复位所有状态，配置 UART，并在模块的 RESET 引脚上输出一个脉冲。阻塞约 20 ms
 * （复位脉冲）；之后配置流程在 BOOT_WAIT_MS 后于 bt_poll() 中进行。
 * 当模块静默超过 DEAD_MS 时，bt_poll() 也会调用它。 */
void bt_init(const char *name)
{
    strncpy(s_name, name && name[0] ? name : "AudioBuddy", sizeof s_name - 1u);
    remote_decoder_init(&s_dec);
    queue_clear();
    s_line_n = s_raw_left = 0;
    s_a2dp = s_hfp = s_hfp_audio = s_avrcp = s_gatt = s_audmode = 0;
    s_ready = 0;
    s_cfg_tries = 0;
    s_best_rssi = -128;
#if !defined(HOST_BUILD)
    uart_init();
    module_reset_pulse();
#endif
    s_booting = 1;
    s_boot_at = now_ms() + BOOT_WAIT_MS;
    s_last_rx = now_ms();
    s_last_ping = now_ms();
}

/* Main-loop worker: drain the RX DMA ring, run timeouts/keep-alive, send the
 * next command. Never blocks (except a full TX ring). `handler` gets events.
 * 主循环工作函数：取空接收 DMA 环形缓冲区，处理超时/保活，发送下一条命令。从不
 * 阻塞（发送环形缓冲区满时除外）。事件交给 `handler`。 */
void bt_poll(bt_event_fn handler)
{
    s_handler = handler;
    uint32_t now = now_ms();
#if !defined(HOST_BUILD)
    /* Read the restart flag BEFORE NDTR: if the error comes in between, the
     * head below may still be a running value, so the restart waits for the
     * next pass, which then reads the final NDTR of the stopped stream.
     * 先读重启标志、再读 NDTR：如果错误恰好发生在两者之间，下面的 head 可能仍是
     * 运行中的值，因此重启推迟到下一轮，那时读到的是已停止的 stream 的最终 NDTR。 */
    uint8_t restart = s_rx_restart;
    /* stm32f4xx_hal_dma.h, __HAL_DMA_GET_COUNTER = NDTR. It counts down from
     * RX_SIZE and reloads to RX_SIZE at the wrap, hence the check. A stopped
     * stream keeps its NDTR (RM0090 10.5.6), so after an error the bytes up
     * to the stop are still read here.
     * stm32f4xx_hal_dma.h，__HAL_DMA_GET_COUNTER = NDTR。它从 RX_SIZE 开始递减，
     * 回绕时重新装载为 RX_SIZE，因此需要这个检查。已停止的 stream 保留其 NDTR
     * （RM0090 10.5.6），因此出错后，停止之前的字节仍会在这里被读出。 */
    uint32_t head = RX_SIZE - __HAL_DMA_GET_COUNTER(&s_dma_rx);   /* DMA write position / DMA 写入位置 */
    if (head >= RX_SIZE) head = 0;
    while (s_rx_tail != head) {
        char c = (char)s_rx[s_rx_tail];
        s_rx_tail = (s_rx_tail + 1u) & (RX_SIZE - 1u);
        rx_byte(c);
    }
    /* UART error (overrun etc.): the HAL stopped the DMA (uart_error). The
     * byte lost in the overrun cannot be recovered; restart at s_rx[0].
     * UART 错误（溢出等）：HAL 已停止 DMA（uart_error）。溢出中丢失的字节无法
     * 恢复；从 s_rx[0] 重新开始。 */
    if (restart) rx_start();
#endif
    if (s_booting && (int32_t)(now - s_boot_at) >= 0) {       /* reset or reboot finished / 复位或重启完成 */
        s_booting = 0;
        queue_clear();
        cfg_start();
    }
    if (s_busy && now - s_cur_t > CMD_TIMEOUT_MS) {
        s_busy = 0;
        s_errors++;
        BTERR("no answer to '%s'", s_cur);
        if (s_cur_flags & CF_CHECK) cfg_check_done();
        if (s_cur_flags & CF_READY) { s_ready = 1; emit(BT_EVT_READY, s_ver, (uint8_t)strlen(s_ver)); }
    }
    /* timeouts of scan / connect
     * 扫描 / 连接超时 */
    if (s_scanning && now - s_scan_t > SCAN_TIMEOUT_MS) { queue_cmd(0, "AT+SCAN=0"); s_scanning = 0; uint8_t f = 0; emit(BT_EVT_SCAN_DONE, &f, 1); report_state(); }
    if (s_connecting && now - s_connect_t > CONNECT_TIMEOUT_MS) { s_connecting = 0; report_state(); }
    /* HFP did not come up with A2DP: connect it ourselves (the headset mic needs it)
     * HFP 没有随 A2DP 一起连上：由我们自己连接（耳机麦克风需要它） */
    if (!s_hfp_checked && s_a2dp >= 3u && now - s_a2dp_up_t > HFP_CHECK_MS) {
        s_hfp_checked = 1;
        if (s_hfp < 2u && s_peer_mac[0]) { char b[32]; snprintf(b, sizeof b, "AT+HFPCONN=%s", s_peer_mac); queue_cmd(0, b); }
    }
    if (s_reopen_voice && (int32_t)(now - s_reopen_at) >= 0) {
        s_reopen_voice = 0;
        if (s_mode_want == LINK_MODE_HFP && !s_hfp_audio) { s_audmode = 0; apply_route(); }
    }
    if (s_ready && !s_busy && now - s_last_ping > PING_MS) { s_last_ping = now; queue_cmd(0, "AT+GATTSTAT"); }
    if (now - s_last_rx > DEAD_MS && !s_booting) {
        BTERR("module silent for %u s: resetting it", (unsigned)(DEAD_MS / 1000u));
        bt_init(s_name);
    }
    send_next();
}

int bt_ready(void) { return s_ready; }

void bt_pair(void)
{
    s_best_mac[0] = 0;
    s_best_rssi = -128;
    s_peer_name[0] = 0;
    s_scanning = 1;
    s_scan_t = now_ms();
    queue_cmd(0, "AT+SCAN=1");                              /* 1 = Classic (BR/EDR) devices / 1 = 经典蓝牙（BR/EDR）设备 */
    report_state();
}

void bt_connect_last(void)
{
    queue_cmd(0, "AT+A2DPCONN");                            /* no address: the last device / 不带地址：连接上一次的设备 */
    s_connecting = 1;
    s_connect_t = now_ms();
    report_state();
}

void bt_disconnect(void)  { queue_cmd(CF_ROUTE, "AT+AUDROUTE=0"); queue_cmd(0, "AT+DSCA"); }
void bt_forget_all(void)  { bt_disconnect(); queue_cmd(0, "AT+PLIST=0"); s_peer_mac[0] = 0; s_peer_name[0] = 0; }

void bt_set_mode(uint8_t mode)
{
    s_mode_want = mode;
    s_reopen_voice = 0;
    apply_route();
}

void bt_resume_stream(void)
{
    if (s_mode_want == LINK_MODE_A2DP && s_a2dp >= 3u && s_a2dp != 5u) {
        queue_cmd(CF_ROUTE, "AT+AUDROUTE=0");           /* re-start the (paused) music route / 重新启动（已暂停的）音乐路由 */
        queue_cmd(CF_ROUTE, "AT+AUDROUTE=1");
        s_audmode = 1;
    }
}

void bt_set_name(const char *name)
{
    char b[48];
    strncpy(s_name, name, sizeof s_name - 1u);
    snprintf(b, sizeof b, "AT+NAME=%s,0", s_name);   queue_cmd(0, b);
    snprintf(b, sizeof b, "AT+LENAME=%s,0", s_name); queue_cmd(0, b);
}

int bt_remote_send(char type, const void *payload, size_t len)
{
    if (s_gatt != 3u || !s_ready) return -1;
    char msg[REMOTE_MAX_LINE], cmd[CMD_MAX];
    size_t n = remote_encode(type, payload, len, msg, sizeof msg);
    if (!n) return -1;
    int h = snprintf(cmd, sizeof cmd, "AT+GATTSEND=%u,", (unsigned)n);
    if (h < 0 || (size_t)h + n + 1u > sizeof cmd) return -1;
    memcpy(cmd + h, msg, n);
    cmd[h + (int)n] = 0;
    return queue_cmd(CF_REMOTE, cmd);
}

int         bt_ble_connected(void) { return s_gatt == 3u; }
const char *bt_version(void)       { return s_ver; }
uint32_t    bt_ms_since_rx(void)   { return now_ms() - s_last_rx; }
uint32_t    bt_errors(void)        { return s_errors + s_q_drops; }
uint32_t    bt_remote_errors(void) { return s_dec.errors; }
void        bt_raw(const char *at) { queue_cmd(0, at); }
void        bt_log_lines(int on)   { s_log = (uint8_t)(on != 0); }

/* Debug pass-through USART1 <-> USART2 with interrupts off. NEVER returns:
 * the board must be reset to leave.
 * 调试直通 USART1 <-> USART2，期间关闭中断。"永不"返回：必须复位板子才能退出。 */
void bt_bridge(void)
{
#if !defined(HOST_BUILD)
    LOGI("bt", "bridge: debug UART <-> module UART at %u baud. Reset the board to leave.", (unsigned)BT_UART_BAUD);
    delay_ms(100);                                           /* let the log drain / 等待日志输出完毕 */
    __disable_irq();
    /* stm32f4xx_hal_uart.c, HAL_UART_Abort: stops the TX interrupt transfer
     * and the RX DMA (DMAR off, HAL_DMA_Abort; its 5 ms timeout is never
     * needed, EN clears within a few cycles) and sets both states READY, so
     * the polling HAL_UART_Receive / HAL_UART_Transmit are accepted.
     * debug_raw_begin() does the same for USART1 (its handle is in debug.c).
     * stm32f4xx_hal_uart.c，HAL_UART_Abort：停止 TX 中断传输和 RX DMA（关闭
     * DMAR，HAL_DMA_Abort；它的 5 ms 超时用不上，EN 在几个周期内就会清零），并把
     * 两个状态都置为 READY，使轮询方式的 HAL_UART_Receive / HAL_UART_Transmit
     * 可以被接受。debug_raw_begin() 对 USART1 做同样的事（其句柄在 debug.c 中）。 */
    (void)HAL_UART_Abort(&s_uart);
    debug_raw_begin();
    /* HAL_UART_Receive with timeout 0 checks RXNE once; reading DR after SR
     * also clears ORE, so no separate overrun handling is needed.
     * HAL_UART_Transmit waits for TXE (and CTS with flow control) and TC;
     * its timeout cannot expire with interrupts off, like the old busy wait.
     * 超时为 0 的 HAL_UART_Receive 只检查一次 RXNE；先读 SR 再读 DR 也会清除
     * ORE，因此无需单独处理溢出。HAL_UART_Transmit 等待 TXE（有流控时还等 CTS）
     * 和 TC；关中断时其超时不会到期，与原来的忙等待相同。 */
    for (;;) {
        int c = debug_raw_getc();
        if (c >= 0) { uint8_t b = (uint8_t)c; (void)HAL_UART_Transmit(&s_uart, &b, 1u, 100u); }
        uint8_t r;
        if (HAL_UART_Receive(&s_uart, &r, 1u, 0u) == HAL_OK) debug_raw_putc(r);
    }
#endif
}

/* ========================================================= host tests == */
void bt_test_feed(const char *text, bt_event_fn handler)
{
    s_handler = handler;
#if defined(HOST_BUILD)
    s_test_now += 10u;
#endif
    for (const char *p = text; *p; p++) rx_byte(*p);
    bt_poll(handler);
}

const char *bt_test_last_tx(void) { return s_last_tx_text; }

#if defined(HOST_BUILD)
void bt_test_advance(uint32_t ms) { s_test_now += ms; }
#endif
