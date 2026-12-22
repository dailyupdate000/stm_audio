/* debug.c -- USART1 console. RM0090 section 30 (USART).
 * debug.c —— USART1 控制台。RM0090 第 30 节（USART）。 */
/*
 * Debug UART: log output and a line-based command input.
 * 调试 UART：日志输出和按行输入的命令。
 *
 * TX path: debug_write() copies bytes into a 2 KB ring (s_tx) and enables the
 *   TXE interrupt; USART1_IRQHandler sends one byte per interrupt and
 *   disables TXE when the ring is empty. If the ring is full, new bytes are
 *   DROPPED: logging must never stall the main loop (audio would underrun).
 *   Ring indices: head = next write (main loop), tail = next send (ISR).
 *   One slot is always kept free so head == tail means "empty".
 * 发送路径：debug_write() 把字节复制到 2 KB 的环形缓冲区（s_tx）并使能 TXE
 *   中断；USART1_IRQHandler 每次中断发送一个字节，环形缓冲区为空时关闭 TXE。
 *   如果环形缓冲区已满，新字节会被丢弃：日志绝不能卡住主循环（否则音频会欠载）。
 *   环形缓冲区索引：head = 下一个写入位置（主循环），tail = 下一个发送位置
 *   （ISR）。始终空出一个槽位，因此 head == tail 表示"空"。
 *
 * RX path: the ISR assembles one line (max RX_LINE-1 chars) in s_rx_line and
 *   sets s_rx_ready on CR or LF. While a line is ready, further input is
 *   ignored until the main loop fetches it with debug_poll_line() (called by
 *   app/console.c). Backspace/DEL edit the line. No echo is sent back.
 * 接收路径：ISR 在 s_rx_line 中拼出一行（最多 RX_LINE-1 个字符），遇到 CR 或
 *   LF 时设置 s_rx_ready。在一行就绪期间，后续输入被忽略，直到主循环用
 *   debug_poll_line()（由 app/console.c 调用）取走它。Backspace/DEL 可编辑该行。
 *   不回显。
 *
 * Contexts: debug_init() at boot (board_init). debug_write/printf/log are
 *   meant for the main loop. debug_assert_fail() can run anywhere, including
 *   fault handlers, because it disables IRQs and polls the UART directly.
 * 调用上下文：debug_init() 在开机时调用（board_init）。debug_write/printf/log
 *   供主循环使用。debug_assert_fail() 可在任何地方运行，包括 fault 处理函数，
 *   因为它会关闭中断并直接轮询 UART。
 *
 * debug_write() and everything built on it (LOGx, debug_printf, printf)
 * are MAIN LOOP ONLY: head is read-modified-written without locking, so a
 * log from an ISR that preempts a main-loop log could garble the ring. No
 * interrupt handler logs today (checked: SysTick, USART1/2, DMA1 streams,
 * RTC wake-up, EXTI0/1). Keep it that way: set a flag in the ISR and log
 * from the main loop.
 * debug_write() 及建立在它之上的一切（LOGx、debug_printf、printf）只能在主循环
 * 中使用：head 的读-改-写没有加锁，因此如果 ISR 中的日志抢占了主循环中的日志，
 * 环形缓冲区可能被搞乱。目前没有任何中断处理函数打印日志（已检查：SysTick、
 * USART1/2、DMA1 各 stream、RTC 唤醒、EXTI0/1）。请保持这一点：在 ISR 中设置
 * 标志，在主循环中打印日志。
 * HINT: at 115200 baud the UART sends ~11.5 bytes/ms, so the 2 KB ring holds
 *       ~180 ms of text. Bursts of logs larger than that are truncated; raise
 *       TX_SIZE (keep it a power of two) if you need long dumps.
 * 提示：115200 波特率下 UART 约每 ms 发送 11.5 字节，因此 2 KB 的环形缓冲区可
 *       容纳约 180 ms 的文本。超过这一量的突发日志会被截断；如需输出长内容，
 *       请增大 TX_SIZE（保持为 2 的幂）。
 */
#include "debug.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TX_SIZE 2048u                     /* power of two / 2 的幂 */
#define RX_LINE 96u                       /* max command line length incl. the 0 / 命令行最大长度，含结尾的 0 */

static char              s_tx[TX_SIZE];
static volatile uint32_t s_tx_head, s_tx_tail;  /* head: main loop writes, tail: ISR / head：主循环写入，tail：ISR 使用 */
static volatile char     s_rx_line[RX_LINE];     /* line being typed (ISR owns it) / 正在输入的行（归 ISR 所有） */
static volatile uint32_t s_rx_len;
static volatile int      s_rx_ready;             /* 1 = complete line waiting for the loop / 1 = 有完整的一行等待主循环处理 */
static char              s_line_copy[RX_LINE];   /* stable copy handed to the caller / 交给调用者的稳定副本 */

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
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    gpio_af(PIN_DBG_TX, 7, GPIO_PP);
    gpio_af(PIN_DBG_RX, 7, GPIO_PULLUP);                  /* idle-high if unplugged / 未接线时保持空闲高电平 */
    /* BRR = fPCLK2 / baud, rounded (84 MHz / 115200 = 729 -> 0.02 % error).
     * With 16x oversampling BRR's mantissa.fraction layout equals the plain
     * integer divisor, so no split is needed.
     * BRR = fPCLK2 / 波特率，四舍五入（84 MHz / 115200 = 729 -> 误差 0.02 %）。
     * 16 倍过采样时，BRR 的 mantissa.fraction 布局就等于普通整数分频值，因此
     * 无需拆分。 */
    USART1->BRR = (PCLK2_HZ + 115200u / 2u) / 115200u;   /* oversampling 16 / 16 倍过采样 */
    /* TE/RE: transmitter/receiver on, RXNEIE: IRQ per received byte, UE: enable.
     * CR1 reset value gives 8 data bits, no parity; CR2 default = 1 stop bit.
     * TE/RE：打开发送器/接收器，RXNEIE：每收到一个字节产生一次中断，UE：使能。
     * CR1 的复位值为 8 个数据位、无校验；CR2 默认 = 1 个停止位。 */
    USART1->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;
    NVIC_SetPriority(USART1_IRQn, 7);                     /* lowest used: below audio, BT / 所用的最低优先级：低于音频、蓝牙 */
    NVIC_EnableIRQ(USART1_IRQn);
}

/*
 * USART1 interrupt: one received byte and/or one transmitted byte per call.
 * Priority 7, so audio DMA and SysTick can preempt it.
 * USART1 中断：每次调用处理一个接收字节和/或一个发送字节。优先级 7，因此音频
 * DMA 和 SysTick 可以抢占它。
 */
void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;
    /* ORE (overrun) also raises the IRQ when RXNEIE is set; reading SR then
     * DR clears it. Without this the IRQ would fire forever after an overrun.
     * 设置了 RXNEIE 时，ORE（溢出）也会触发该中断；先读 SR 再读 DR 可将其清除。
     * 如果不这样做，发生溢出后中断会无休止地触发。 */
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        char c = (char)USART1->DR;                         /* also clears ORE / 同时清除 ORE */
        if (!s_rx_ready) {                                 /* else: drop until polled / 否则：在被取走前丢弃 */
            if (c == '\r' || c == '\n') {
                /* empty lines are ignored, so CR+LF gives one line, not two
                 * 空行被忽略，因此 CR+LF 只产生一行，而不是两行 */
                if (s_rx_len) { s_rx_line[s_rx_len] = 0; s_rx_ready = 1; }
            } else if (c == 0x08 || c == 0x7F) {          /* BS or DEL / BS 或 DEL */
                if (s_rx_len) s_rx_len--;
            } else if (s_rx_len < RX_LINE - 1u) {          /* too long: extra chars dropped / 过长：多余字符被丢弃 */
                s_rx_line[s_rx_len++] = c;
            }
        }
    }
    /* TXE is set whenever DR is empty, so only act on it while TXEIE is on
     * 只要 DR 为空 TXE 就会置位，因此只在 TXEIE 打开时才处理它 */
    if ((USART1->CR1 & USART_CR1_TXEIE) && (sr & USART_SR_TXE)) {
        if (s_tx_tail != s_tx_head) {
            USART1->DR = (uint8_t)s_tx[s_tx_tail];
            s_tx_tail = (s_tx_tail + 1u) & (TX_SIZE - 1u);  /* wrap: TX_SIZE is 2^n / 回绕：TX_SIZE 为 2^n */
        } else {
            USART1->CR1 &= ~USART_CR1_TXEIE;               /* ring empty: stop TX IRQ / 环形缓冲区为空：停止发送中断 */
        }
    }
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
    /* (Re)start the TX interrupt. Note: CR1 |= is a read-modify-write that
     * races with the ISR clearing TXEIE; the worst case is one extra IRQ that
     * finds the ring empty and clears TXEIE again, which is harmless.
     * （重新）启动发送中断。注意：CR1 |= 是读-改-写操作，会与 ISR 清除 TXEIE
     * 产生竞争；最坏情况是多出一次中断，它发现环形缓冲区为空并再次清除 TXEIE，
     * 这是无害的。 */
    USART1->CR1 |= USART_CR1_TXEIE;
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
 * main.c. Never returns. Interrupts are disabled, so it polls TXE itself
 * instead of using the ring; text already in the ring is NOT flushed first.
 * 最后手段的打印，供 ASSERT（debug.h）和 main.c 中的 fault 处理函数使用。永不
 * 返回。中断已被关闭，因此它自己轮询 TXE 而不使用环形缓冲区；环形缓冲区中已有
 * 的文本不会先被发送出去。
 */
void debug_assert_fail(const char *file, int line, const char *expr)
{
    __disable_irq();
    /* write synchronously: the IRQ-driven path is off now
     * 同步写出：中断驱动的路径此时已关闭 */
    char buf[160];
    int n = snprintf(buf, sizeof buf, "\r\nASSERT %s:%d: %s\r\n", file, line, expr);
    /* snprintf returns the length it WANTED: clamp it, or a long path +
     * message (the fault handlers' text) would send bytes past buf
     * snprintf 返回的是它"想要"的长度：必须加以限制，否则长路径 + 消息（fault
     * 处理函数的文本）会发送超出 buf 的字节 */
    if (n < 0) n = 0;
    if (n > (int)sizeof buf - 1) n = (int)sizeof buf - 1;
    for (int i = 0; i < n; i++) {
        while (!(USART1->SR & USART_SR_TXE)) { }
        USART1->DR = (uint8_t)buf[i];
    }
    while (!(USART1->SR & USART_SR_TC)) { }     /* last byte fully sent before reset / 复位前确保最后一个字节已完全发出 */
    /* Stop here only if a debugger is attached: without one, BKPT escalates to
     * a HardFault, and inside a fault handler that would lock the core up.
     * 只有连接了调试器时才在此停下：没有调试器时 BKPT 会升级为 HardFault，而在
     * fault 处理函数内部这会使内核锁死（lockup）。 */
    if (CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) __BKPT(0);
    NVIC_SystemReset();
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
