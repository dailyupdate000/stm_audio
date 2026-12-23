/* debug.c -- USART1 console on the STM32Cube HAL (stm32f4xx_hal_uart.c).
 * RM0090 section 30 (USART).
 * debug.c —— 基于 STM32Cube HAL（stm32f4xx_hal_uart.c）的 USART1 控制台。
 * RM0090 第 30 节（USART）。 */
/*
 * Debug UART: log output and a line-based command input.
 * 调试 UART：日志输出和按行输入的命令。
 *
 * TX path: debug_write() copies bytes into a 2 KB ring (s_tx) and starts
 *   HAL_UART_Transmit_IT on the contiguous part between tail and head (up to
 *   the end of the array). The HAL sends it byte by byte from the TXE
 *   interrupt; its Tx-complete callback (tx_done) advances tail past that
 *   chunk and starts the next one, until the ring is empty. If the ring is
 *   full, new bytes are DROPPED: logging must never stall the main loop
 *   (audio would underrun).
 *   Ring indices: head = next write (main loop), tail = first byte not yet
 *   sent (callback). s_tx_len = size of the chunk the HAL is sending, 0 = idle.
 *   One slot is always kept free so head == tail means "empty".
 * 发送路径：debug_write() 把字节复制到 2 KB 的环形缓冲区（s_tx），并对 tail 到
 *   head 之间的连续部分（最多到数组末尾）启动 HAL_UART_Transmit_IT。HAL 在 TXE
 *   中断中逐字节发送；其发送完成回调（tx_done）把 tail 移过这一段并启动下一段，
 *   直到环形缓冲区为空。如果环形缓冲区已满，新字节会被丢弃：日志绝不能卡住
 *   主循环（否则音频会欠载）。
 *   环形缓冲区索引：head = 下一个写入位置（主循环），tail = 第一个尚未发送的
 *   字节（回调）。s_tx_len = HAL 正在发送的这一段的长度，0 = 空闲。
 *   始终空出一个槽位，因此 head == tail 表示"空"。
 *
 * RX path: HAL_UART_Receive_IT of one byte, re-armed in the Rx-complete
 *   callback (rx_done). The callback assembles one line (max RX_LINE-1
 *   chars) in s_rx_line and sets s_rx_ready on CR or LF. While a line is
 *   ready, further input is ignored until the main loop fetches it with
 *   debug_poll_line() (called by app/console.c). Backspace/DEL edit the
 *   line. No echo is sent back.
 * 接收路径：每次用 HAL_UART_Receive_IT 接收一个字节，并在接收完成回调（rx_done）
 *   中重新启动。回调在 s_rx_line 中拼出一行（最多 RX_LINE-1 个字符），遇到 CR
 *   或 LF 时设置 s_rx_ready。在一行就绪期间，后续输入被忽略，直到主循环用
 *   debug_poll_line()（由 app/console.c 调用）取走它。Backspace/DEL 可编辑该行。
 *   不回显。
 *
 * Contexts: debug_init() at boot (board_init). debug_write/printf/log are
 *   meant for the main loop. debug_assert_fail() can run anywhere, including
 *   fault handlers, because it disables IRQs, aborts the interrupt transfer
 *   and sends with the HAL's polling HAL_UART_Transmit.
 * 调用上下文：debug_init() 在开机时调用（board_init）。debug_write/printf/log
 *   供主循环使用。debug_assert_fail() 可在任何地方运行，包括 fault 处理函数，
 *   因为它会关闭中断、中止中断方式的传输，并用 HAL 的轮询函数
 *   HAL_UART_Transmit 发送。
 *
 * debug_write() and everything built on it (LOGx, debug_printf, printf)
 * are MAIN LOOP ONLY: head is read-modified-written without locking, so a
 * log from an ISR that preempts a main-loop log could garble the ring. No
 * interrupt handler logs today (checked: SysTick, USART1/2, DMA1 streams,
 * RTC wake-up, EXTI0/1). Keep it that way: set a flag in the ISR and log
 * from the main loop. (The HAL handle is shared by the main loop and the
 * USART1 interrupt too: the main loop touches it only with USART1_IRQn
 * masked, see tx_kick_main().)
 * debug_write() 及建立在它之上的一切（LOGx、debug_printf、printf）只能在主循环
 * 中使用：head 的读-改-写没有加锁，因此如果 ISR 中的日志抢占了主循环中的日志，
 * 环形缓冲区可能被搞乱。目前没有任何中断处理函数打印日志（已检查：SysTick、
 * USART1/2、DMA1 各 stream、RTC 唤醒、EXTI0/1）。请保持这一点：在 ISR 中设置
 * 标志，在主循环中打印日志。（HAL 句柄同样由主循环和 USART1 中断共用：主循环
 * 只在屏蔽 USART1_IRQn 的情况下访问它，见 tx_kick_main()。）
 * HINT: at 115200 baud the UART sends ~11.5 bytes/ms, so the 2 KB ring holds
 *       ~180 ms of text. Bursts of logs larger than that are truncated; raise
 *       TX_SIZE (keep it a power of two) if you need long dumps.
 * 提示：115200 波特率下 UART 约每 ms 发送 11.5 字节，因此 2 KB 的环形缓冲区可
 *       容纳约 180 ms 的文本。超过这一量的突发日志会被截断；如需输出长内容，
 *       请增大 TX_SIZE（保持为 2 的幂）。
 */
#include "debug.h"
#include "board.h"
#include "systime.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TX_SIZE 2048u                     /* power of two / 2 的幂 */
#define RX_LINE 96u                       /* max command line length incl. the 0 / 命令行最大长度，含结尾的 0 */
#define DBG_BAUD 115200u
#define DBG_FAULT_TIMEOUT_MS 100u         /* see debug_assert_fail / 见 debug_assert_fail */

static UART_HandleTypeDef s_uart;                /* USART1, owned by this file / USART1，归本文件所有 */
static char              s_tx[TX_SIZE];
static volatile uint32_t s_tx_head, s_tx_tail;  /* head: main loop writes, tail: TxCplt callback / head：主循环写入，tail：发送完成回调使用 */
static volatile uint32_t s_tx_len;               /* chunk in flight in the HAL, 0 = idle / HAL 正在发送的段长，0 = 空闲 */
static uint8_t           s_rx_byte;              /* HAL_UART_Receive_IT target / HAL_UART_Receive_IT 的接收目标 */
static volatile char     s_rx_line[RX_LINE];     /* line being typed (ISR owns it) / 正在输入的行（归 ISR 所有） */
static volatile uint32_t s_rx_len;
static volatile int      s_rx_ready;             /* 1 = complete line waiting for the loop / 1 = 有完整的一行等待主循环处理 */
static char              s_line_copy[RX_LINE];   /* stable copy handed to the caller / 交给调用者的稳定副本 */

/*
 * Start sending the next contiguous part of the ring, if the HAL is idle
 * and there is something to send. Runs in the USART1 interrupt (tx_done) or
 * in the main loop with USART1_IRQn masked (tx_kick_main), never both at
 * once. The chunk stops at the end of the array; the rest after the wrap
 * goes in the next chunk. tail is only advanced when the chunk is complete,
 * so debug_write() never overwrites bytes the HAL is still reading.
 * 如果 HAL 空闲且有数据要发送，则开始发送环形缓冲区中下一段连续数据。它在
 * USART1 中断中（tx_done）运行，或在主循环中屏蔽 USART1_IRQn 后运行
 * （tx_kick_main），两者绝不会同时运行。一段数据止于数组末尾；回绕之后的部分
 * 放在下一段。只有整段发完才推进 tail，因此 debug_write() 绝不会覆盖 HAL 仍在
 * 读取的字节。
 */
static void tx_kick(void)
{
    if (s_tx_len != 0u) return;                          /* chunk in flight / 有一段正在发送 */
    uint32_t head = s_tx_head, tail = s_tx_tail;
    if (head == tail) return;                            /* ring empty / 环形缓冲区为空 */
    uint32_t n = (head > tail ? head : TX_SIZE) - tail;  /* up to head or the array end / 到 head 或数组末尾为止 */
    s_tx_len = n;
    /* stm32f4xx_hal_uart.c, HAL_UART_Transmit_IT: enables TXEIE, sends one
     * byte per TXE interrupt, then TCIE; TxCpltCallback after the last byte
     * has left the shift register. HAL_BUSY (gState not READY, e.g. before
     * debug_init) leaves the bytes queued for the next attempt.
     * stm32f4xx_hal_uart.c，HAL_UART_Transmit_IT：使能 TXEIE，每次 TXE 中断发送
     * 一个字节，然后使能 TCIE；最后一个字节离开移位寄存器后调用 TxCpltCallback。
     * 返回 HAL_BUSY（gState 不为 READY，例如在 debug_init 之前）时，字节留在队列
     * 中等待下一次尝试。 */
    if (HAL_UART_Transmit_IT(&s_uart, (const uint8_t *)&s_tx[tail], (uint16_t)n) != HAL_OK)
        s_tx_len = 0;
}

/* Main-loop side of tx_kick: masking only USART1_IRQn keeps the HAL handle
 * consistent without delaying the audio interrupts.
 * tx_kick 的主循环一侧：只屏蔽 USART1_IRQn 即可保证 HAL 句柄的一致性，而不会
 * 延迟音频中断。 */
static void tx_kick_main(void)
{
    HAL_NVIC_DisableIRQ(USART1_IRQn);
    tx_kick();
    HAL_NVIC_EnableIRQ(USART1_IRQn);
}

/* HAL Tx-complete callback (USART1 interrupt): the chunk is out, move tail
 * past it and send the next one.
 * HAL 发送完成回调（USART1 中断）：这一段已发完，把 tail 移过它并发送下一段。 */
static void tx_done(UART_HandleTypeDef *h)
{
    (void)h;
    s_tx_tail = (s_tx_tail + s_tx_len) & (TX_SIZE - 1u); /* wrap: TX_SIZE is 2^n / 回绕：TX_SIZE 为 2^n */
    s_tx_len = 0;
    tx_kick();
}

/* HAL Rx-complete callback (USART1 interrupt): one byte in s_rx_byte. Line
 * editing as before, then re-arm the 1-byte reception.
 * HAL 接收完成回调（USART1 中断）：s_rx_byte 中有一个字节。按原来的方式编辑
 * 行，然后重新启动 1 字节接收。 */
static void rx_done(UART_HandleTypeDef *h)
{
    char c = (char)s_rx_byte;
    if (!s_rx_ready) {                                   /* else: drop until polled / 否则：在被取走前丢弃 */
        if (c == '\r' || c == '\n') {
            /* empty lines are ignored, so CR+LF gives one line, not two
             * 空行被忽略，因此 CR+LF 只产生一行，而不是两行 */
            if (s_rx_len) { s_rx_line[s_rx_len] = 0; s_rx_ready = 1; }
        } else if (c == 0x08 || c == 0x7F) {            /* BS or DEL / BS 或 DEL */
            if (s_rx_len) s_rx_len--;
        } else if (s_rx_len < RX_LINE - 1u) {            /* too long: extra chars dropped / 过长：多余字符被丢弃 */
            s_rx_line[s_rx_len++] = c;
        }
    }
    (void)HAL_UART_Receive_IT(h, &s_rx_byte, 1u);
}

/* HAL error callback (USART1 interrupt). stm32f4xx_hal_uart.c,
 * HAL_UART_IRQHandler: on overrun (ORE) the reception is aborted
 * (UART_EndRxTransfer, RxState = READY) after the byte in DR was read, which
 * also clears ORE (SR then DR read, RM0090 30.6.1). Noise/framing errors do
 * not stop the reception. Re-arm whenever the receiver is idle, so the
 * console keeps working after an overrun, as before.
 * HAL 错误回调（USART1 中断）。stm32f4xx_hal_uart.c，HAL_UART_IRQHandler：发生
 * 溢出（ORE）时，读出 DR 中的字节（这也清除了 ORE：先读 SR 再读 DR，RM0090
 * 30.6.1）之后接收会被中止（UART_EndRxTransfer，RxState = READY）。噪声/帧错误
 * 不会停止接收。只要接收器空闲就重新启动接收，使控制台在溢出后仍像以前一样
 * 正常工作。 */
static void uart_error(UART_HandleTypeDef *h)
{
    if (h->RxState == HAL_UART_STATE_READY) (void)HAL_UART_Receive_IT(h, &s_rx_byte, 1u);
}

/*
 * Configure USART1 at 115200 8N1 on PIN_DBG_TX/RX (board.h: PB6/PB7 on the
 * Discovery board, PA9/PA10 on the PCB), both AF7. RX interrupt on, TX
 * interrupt only while there is data to send.
 * 在 PIN_DBG_TX/RX 上把 USART1 配置为 115200 8N1（board.h：Discovery 板上为
 * PB6/PB7，PCB 上为 PA9/PA10），两者都是 AF7。接收中断常开，发送中断只在有数据
 * 要发送时打开。
 */
void debug_init(void)
{
    __HAL_RCC_USART1_CLK_ENABLE();
    GPIO_InitTypeDef io = {0};
    io.Mode      = GPIO_MODE_AF_PP;
    io.Pull      = GPIO_NOPULL;
    io.Speed     = GPIO_SPEED_FREQ_MEDIUM;
    io.Alternate = GPIO_AF7_USART1;
    io.Pin       = AB_GPIO_MASK(PIN_DBG_TX);
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_DBG_TX), &io);
    io.Pull      = GPIO_PULLUP;                           /* idle-high if unplugged / 未接线时保持空闲高电平 */
    io.Pin       = AB_GPIO_MASK(PIN_DBG_RX);
    HAL_GPIO_Init(AB_GPIO_PORT(PIN_DBG_RX), &io);

    /* stm32f4xx_hal_uart.c, HAL_UART_Init / UART_SetConfig: BRR from
     * HAL_RCC_GetPCLK2Freq() (84 MHz) with 16x oversampling -> 729, the same
     * divisor as before (0.02 % error). MSP callback = the HAL's empty weak
     * default: clock and pins are set up above.
     * stm32f4xx_hal_uart.c，HAL_UART_Init / UART_SetConfig：BRR 由
     * HAL_RCC_GetPCLK2Freq()（84 MHz）按 16 倍过采样算出 -> 729，与以前的分频值
     * 相同（误差 0.02 %）。MSP 回调 = HAL 的空弱定义：时钟和引脚已在上面配置。 */
    s_uart.Instance          = USART1;
    s_uart.Init.BaudRate     = DBG_BAUD;
    s_uart.Init.WordLength   = UART_WORDLENGTH_8B;
    s_uart.Init.StopBits     = UART_STOPBITS_1;
    s_uart.Init.Parity       = UART_PARITY_NONE;
    s_uart.Init.Mode         = UART_MODE_TX_RX;
    s_uart.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    s_uart.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&s_uart) != HAL_OK) return;        /* only fails on a NULL handle / 只有句柄为 NULL 时才会失败 */
    /* USE_HAL_UART_REGISTER_CALLBACKS = 1: callbacks per handle; registered
     * after HAL_UART_Init, which resets them to the weak defaults.
     * USE_HAL_UART_REGISTER_CALLBACKS = 1：每个句柄单独注册回调；必须在
     * HAL_UART_Init 之后注册，因为它会把回调重置为弱定义的默认函数。 */
    HAL_UART_RegisterCallback(&s_uart, HAL_UART_TX_COMPLETE_CB_ID, tx_done);
    HAL_UART_RegisterCallback(&s_uart, HAL_UART_RX_COMPLETE_CB_ID, rx_done);
    HAL_UART_RegisterCallback(&s_uart, HAL_UART_ERROR_CB_ID, uart_error);

    HAL_NVIC_SetPriority(USART1_IRQn, 7, 0);              /* lowest used: below audio, BT / 所用的最低优先级：低于音频、蓝牙 */
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    (void)HAL_UART_Receive_IT(&s_uart, &s_rx_byte, 1u);
    tx_kick_main();                                       /* text queued before init / 发送 init 之前排队的文本 */
}

/*
 * USART1 interrupt: the HAL handler moves one received and/or transmitted
 * byte and calls rx_done / tx_done / uart_error. Priority 7, so audio DMA
 * and SysTick can preempt it.
 * USART1 中断：HAL 处理函数收发一个字节，并调用 rx_done / tx_done / uart_error。
 * 优先级 7，因此音频 DMA 和 SysTick 可以抢占它。
 */
void USART1_IRQHandler(void)
{
    HAL_UART_IRQHandler(&s_uart);
}

/*
 * Queue n bytes for sending. Never blocks; bytes that do not fit are lost.
 * Raw bytes, no CR/LF translation.
 * 把 n 个字节放入发送队列。从不阻塞；放不下的字节会丢失。原始字节，不做 CR/LF
 * 转换。
 */
void debug_write(const char *s, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t next = (s_tx_head + 1u) & (TX_SIZE - 1u);
        if (next == s_tx_tail) break;                    /* full: drop, never block audio / 已满：丢弃，绝不阻塞音频 */
        s_tx[s_tx_head] = s[i];
        s_tx_head = next;                                /* publish after the byte is stored / 字节存好之后再发布 */
    }
    /* (Re)start the HAL transfer if it is idle; if a chunk is in flight,
     * tx_done picks the new bytes up when it completes.
     * 如果 HAL 空闲则（重新）启动传输；如果有一段正在发送，tx_done 在它完成时
     * 会接着发送新字节。 */
    tx_kick_main();
}

/* printf to the console. Output longer than 159 chars is truncated. Uses
 * 160 bytes of stack.
 * 向控制台 printf。超过 159 个字符的输出会被截断。占用 160 字节栈。 */
void debug_printf(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    /* vsnprintf returns the length it WANTED to write; clamp to what fits
     * vsnprintf 返回的是它"想要"写入的长度；将其限制在实际能容纳的范围内 */
    if (n > 0) debug_write(buf, (uint32_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}

/*
 * Backend of LOGE/LOGI/LOGV (debug.h). Formats
 *   "[sssss.mmm] L tag: message\r\n"
 * with the millis() timestamp, then queues it. Messages are cut to fit 192
 * bytes in total; CR LF is always appended.
 * LOGE/LOGI/LOGV（debug.h）的后端。用 millis() 时间戳按上述格式生成文本，然后
 * 放入队列。消息会被截断以使总长不超过 192 字节；结尾总是追加 CR LF。
 */
void debug_log(char level, const char *tag, const char *fmt, ...)
{
    char buf[192];
    uint32_t t = millis();
    int n = snprintf(buf, sizeof buf, "[%5lu.%03lu] %c %s: ",
                     (unsigned long)(t / 1000u), (unsigned long)(t % 1000u), level, tag);
    /* a very long tag: keep room for the message size below to stay > 0
     * tag 非常长时：留出空间，使下面的消息长度保持 > 0 */
    if (n < 0) n = 0;
    if (n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    va_list ap;
    va_start(ap, fmt);
    /* leave 2 bytes free for the CR LF added below
     * 为下面追加的 CR LF 留出 2 个字节 */
    n += vsnprintf(buf + n, sizeof buf - (size_t)n - 2u, fmt, ap);
    va_end(ap);
    /* clamp after truncation: index of the terminating 0 that vsnprintf wrote
     * 截断后进行限制：取 vsnprintf 写入的结尾 0 的索引 */
    if (n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';
    debug_write(buf, (uint32_t)n);
}

/*
 * Main loop: return the last complete typed line, or 0 if none yet.
 * The returned pointer stays valid until the next call. Copying first and
 * then clearing s_rx_ready lets the ISR start a new line immediately
 * without overwriting the one being processed.
 * 主循环：返回最近输入的完整一行，尚无时返回 0。返回的指针在下次调用前一直
 * 有效。先复制再清除 s_rx_ready，使 ISR 可以立即开始接收新的一行，而不会覆盖
 * 正在处理的那一行。
 */
const char *debug_poll_line(void)
{
    if (!s_rx_ready) return 0;
    memcpy(s_line_copy, (const char *)s_rx_line, RX_LINE);
    s_rx_len = 0;          /* safe: the ISR does not touch the line while ready / 安全：就绪期间 ISR 不会动这一行 */
    s_rx_ready = 0;        /* hand the RX buffer back to the ISR / 把接收缓冲区交还给 ISR */
    return s_line_copy;
}

/*
 * Last-resort print, used by ASSERT (debug.h) and the fault handlers in
 * main.c. Never returns. Interrupts are disabled, so it sends with the HAL's
 * polling HAL_UART_Transmit instead of using the ring; text already in the
 * ring is NOT flushed first (an interrupted chunk is cut off).
 * 最后手段的打印，供 ASSERT（debug.h）和 main.c 中的 fault 处理函数使用。永不
 * 返回。中断已被关闭，因此它用 HAL 的轮询函数 HAL_UART_Transmit 发送，而不使用
 * 环形缓冲区；环形缓冲区中已有的文本不会先被发送出去（被打断的那一段会被截断）。
 */
void debug_assert_fail(const char *file, int line, const char *expr)
{
    __disable_irq();
    /* write synchronously: the IRQ-driven path is off now (the main loop
     * may have been interrupted inside a HAL call; HAL_UART_Transmit takes no
     * lock in this HAL version, so the handle can still be used)
     * 同步写出：中断驱动的路径此时已关闭（主循环可能在某个 HAL 调用中被打断；
     * 此版本 HAL 的 HAL_UART_Transmit 不加锁，因此句柄仍可使用） */
    char buf[160];
    int n = snprintf(buf, sizeof buf, "\r\nASSERT %s:%d: %s\r\n", file, line, expr);
    /* snprintf returns the length it WANTED: clamp it, or a long path +
     * message (the fault handlers' text) would send bytes past buf
     * snprintf 返回的是它"想要"的长度：必须加以限制，否则长路径 + 消息（fault
     * 处理函数的文本）会发送超出 buf 的字节 */
    if (n < 0) n = 0;
    if (n > (int)sizeof buf - 1) n = (int)sizeof buf - 1;
    if (s_uart.Instance != NULL && n > 0) {      /* NULL: debug_init not run yet / NULL：尚未运行 debug_init */
        /* stm32f4xx_hal_uart.c, HAL_UART_AbortTransmit: clears TXEIE/TCIE and
         * sets gState = READY, so HAL_UART_Transmit is not refused with
         * HAL_BUSY when the fault hit during an interrupt transfer.
         * stm32f4xx_hal_uart.c，HAL_UART_AbortTransmit：清除 TXEIE/TCIE 并置
         * gState = READY，这样即使 fault 发生在中断方式传输期间，
         * HAL_UART_Transmit 也不会以 HAL_BUSY 拒绝。 */
        (void)HAL_UART_AbortTransmit(&s_uart);
        s_tx_len = 0;
        /* HAL_UART_Transmit polls TXE per byte and TC at the end (last byte
         * fully sent before reset). Its timeout counts HAL_GetTick(), which
         * stands still with interrupts off, so like the old loop it waits as
         * long as needed; USART1 has no flow control, so TXE always comes.
         * HAL_UART_Transmit 每个字节轮询 TXE，最后轮询 TC（复位前确保最后一个
         * 字节已完全发出）。其超时依赖 HAL_GetTick()，而关中断时它不走，因此与
         * 原来的循环一样会一直等到发完；USART1 没有流控，TXE 总会到来。 */
        (void)HAL_UART_Transmit(&s_uart, (const uint8_t *)buf, (uint16_t)n, DBG_FAULT_TIMEOUT_MS);
    }
    /* Stop here only if a debugger is attached: without one, BKPT escalates to
     * a HardFault, and inside a fault handler that would lock the core up.
     * 只有连接了调试器时才在此停下：没有调试器时 BKPT 会升级为 HardFault，而在
     * fault 处理函数内部这会使内核锁死（lockup）。
     * DHCSR is a Cortex-M core debug register: the HAL has no accessor for
     * it, so it is read through CMSIS.
     * DHCSR 是 Cortex-M 内核调试寄存器：HAL 没有提供访问函数，因此通过 CMSIS
     * 读取。 */
    if (CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) __BKPT(0);
    HAL_NVIC_SystemReset();                     /* stm32f4xx_hal_cortex.c / 见 stm32f4xx_hal_cortex.c */
}

/*
 * Raw polled access for the Bluetooth pass-through (bt_bridge() in
 * drv/bt_module.c), which runs forever with interrupts off. The handle
 * stays private to this file; these three calls are the only way in.
 * 供蓝牙直通（drv/bt_module.c 中的 bt_bridge()）使用的原始轮询访问，直通在关中断
 * 的情况下永久运行。句柄仍是本文件私有的；只能通过这三个函数访问。
 */
void debug_raw_begin(void)
{
    /* stm32f4xx_hal_uart.c, HAL_UART_Abort: stops the interrupt TX/RX
     * transfers (TXEIE, TCIE, RXNEIE, EIE off) and sets both states READY,
     * so the polling calls below are accepted.
     * stm32f4xx_hal_uart.c，HAL_UART_Abort：停止中断方式的收发传输（关闭
     * TXEIE、TCIE、RXNEIE、EIE），并把两个状态都置为 READY，使下面的轮询函数
     * 可以被接受。 */
    if (s_uart.Instance != NULL) (void)HAL_UART_Abort(&s_uart);
    s_tx_len = 0;
}

/* One received byte (0..255), or -1 if none. Timeout 0: HAL_UART_Receive
 * only checks RXNE once.
 * 返回一个收到的字节（0..255），没有则返回 -1。超时为 0：HAL_UART_Receive 只
 * 检查一次 RXNE。 */
int debug_raw_getc(void)
{
    uint8_t b;
    if (s_uart.Instance == NULL) return -1;
    return HAL_UART_Receive(&s_uart, &b, 1u, 0u) == HAL_OK ? (int)b : -1;
}

/* Send one byte, waiting for TXE and TC (HAL_UART_Transmit). The timeout
 * cannot expire with interrupts off (HAL_GetTick stands still); USART1 has
 * no flow control, so the byte always goes out.
 * 发送一个字节，等待 TXE 和 TC（HAL_UART_Transmit）。关中断时超时不会到期
 * （HAL_GetTick 不走）；USART1 没有流控，因此字节总能发出。 */
void debug_raw_putc(uint8_t c)
{
    if (s_uart.Instance != NULL) (void)HAL_UART_Transmit(&s_uart, &c, 1u, DBG_FAULT_TIMEOUT_MS);
}

/* printf() retarget for Keil MicroLIB (Options > Target > Use MicroLIB)
 * 为 Keil MicroLIB 重定向 printf()（Options > Target > Use MicroLIB） */
/* Every printf() byte goes through the same non-blocking ring as LOGx.
 * HINT: prefer LOGI over printf in new code: it adds the timestamp and tag
 *       and can be compiled out with LOG_LEVEL.
 * printf() 的每个字节都与 LOGx 一样经过同一个非阻塞的环形缓冲区。
 * 提示：新代码中优先使用 LOGI 而不是 printf：它会加上时间戳和 tag，并且可以
 *       通过 LOG_LEVEL 在编译时去掉。 */
int fputc(int c, FILE *f)
{
    (void)f;
    char ch = (char)c;
    debug_write(&ch, 1);
    return c;
}
