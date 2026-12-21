/* debug.c -- USART1 console. RM0090 section 30 (USART). */
/*
 * Debug UART: log output and a line-based command input.
 *
 * TX path: debug_write() copies bytes into a 2 KB ring (s_tx) and enables the
 *   TXE interrupt; USART1_IRQHandler sends one byte per interrupt and
 *   disables TXE when the ring is empty. If the ring is full, new bytes are
 *   DROPPED: logging must never stall the main loop (audio would underrun).
 *   Ring indices: head = next write (main loop), tail = next send (ISR).
 *   One slot is always kept free so head == tail means "empty".
 *
 * RX path: the ISR assembles one line (max RX_LINE-1 chars) in s_rx_line and
 *   sets s_rx_ready on CR or LF. While a line is ready, further input is
 *   ignored until the main loop fetches it with debug_poll_line() (called by
 *   app/console.c). Backspace/DEL edit the line. No echo is sent back.
 *
 * Contexts: debug_init() at boot (board_init). debug_write/printf/log are
 *   meant for the main loop. debug_assert_fail() can run anywhere, including
 *   fault handlers, because it disables IRQs and polls the UART directly.
 *
 * debug_write() and everything built on it (LOGx, debug_printf, printf)
 * are MAIN LOOP ONLY: head is read-modified-written without locking, so a
 * log from an ISR that preempts a main-loop log could garble the ring. No
 * interrupt handler logs today (checked: SysTick, USART1/2, DMA1 streams,
 * RTC wake-up, EXTI0/1). Keep it that way: set a flag in the ISR and log
 * from the main loop.
 * HINT: at 115200 baud the UART sends ~11.5 bytes/ms, so the 2 KB ring holds
 *       ~180 ms of text. Bursts of logs larger than that are truncated; raise
 *       TX_SIZE (keep it a power of two) if you need long dumps.
 */
#include "debug.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TX_SIZE 2048u                     /* power of two */
#define RX_LINE 96u                       /* max command line length incl. the 0 */

static char              s_tx[TX_SIZE];
static volatile uint32_t s_tx_head, s_tx_tail;  /* head: main loop writes, tail: ISR */
static volatile char     s_rx_line[RX_LINE];     /* line being typed (ISR owns it) */
static volatile uint32_t s_rx_len;
static volatile int      s_rx_ready;             /* 1 = complete line waiting for the loop */
static char              s_line_copy[RX_LINE];   /* stable copy handed to the caller */

/*
 * Configure USART1 at 115200 8N1 on PIN_DBG_TX/RX (board.h: PB6/PB7 on the
 * Discovery board, PA9/PA10 on the PCB), both AF7. RX interrupt on, TX
 * interrupt only while there is data to send.
 */
void debug_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    gpio_af(PIN_DBG_TX, 7, GPIO_PP);
    gpio_af(PIN_DBG_RX, 7, GPIO_PULLUP);                  /* idle-high if unplugged */
    /* BRR = fPCLK2 / baud, rounded (84 MHz / 115200 = 729 -> 0.02 % error).
     * With 16x oversampling BRR's mantissa.fraction layout equals the plain
     * integer divisor, so no split is needed. */
    USART1->BRR = (PCLK2_HZ + 115200u / 2u) / 115200u;   /* oversampling 16 */
    /* TE/RE: transmitter/receiver on, RXNEIE: IRQ per received byte, UE: enable.
     * CR1 reset value gives 8 data bits, no parity; CR2 default = 1 stop bit. */
    USART1->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;
    NVIC_SetPriority(USART1_IRQn, 7);                     /* lowest used: below audio, BT */
    NVIC_EnableIRQ(USART1_IRQn);
}

/*
 * USART1 interrupt: one received byte and/or one transmitted byte per call.
 * Priority 7, so audio DMA and SysTick can preempt it.
 */
void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;
    /* ORE (overrun) also raises the IRQ when RXNEIE is set; reading SR then
     * DR clears it. Without this the IRQ would fire forever after an overrun. */
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        char c = (char)USART1->DR;                         /* also clears ORE */
        if (!s_rx_ready) {                                 /* else: drop until polled */
            if (c == '\r' || c == '\n') {
                /* empty lines are ignored, so CR+LF gives one line, not two */
                if (s_rx_len) { s_rx_line[s_rx_len] = 0; s_rx_ready = 1; }
            } else if (c == 0x08 || c == 0x7F) {          /* BS or DEL */
                if (s_rx_len) s_rx_len--;
            } else if (s_rx_len < RX_LINE - 1u) {          /* too long: extra chars dropped */
                s_rx_line[s_rx_len++] = c;
            }
        }
    }
    /* TXE is set whenever DR is empty, so only act on it while TXEIE is on */
    if ((USART1->CR1 & USART_CR1_TXEIE) && (sr & USART_SR_TXE)) {
        if (s_tx_tail != s_tx_head) {
            USART1->DR = (uint8_t)s_tx[s_tx_tail];
            s_tx_tail = (s_tx_tail + 1u) & (TX_SIZE - 1u);  /* wrap: TX_SIZE is 2^n */
        } else {
            USART1->CR1 &= ~USART_CR1_TXEIE;               /* ring empty: stop TX IRQ */
        }
    }
}

/*
 * Queue n bytes for sending. Never blocks; bytes that do not fit are lost.
 * Raw bytes, no CR/LF translation.
 */
void debug_write(const char *s, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t next = (s_tx_head + 1u) & (TX_SIZE - 1u);
        if (next == s_tx_tail) break;                    /* full: drop, never block audio */
        s_tx[s_tx_head] = s[i];
        s_tx_head = next;                                /* publish after the byte is stored */
    }
    /* (Re)start the TX interrupt. Note: CR1 |= is a read-modify-write that
     * races with the ISR clearing TXEIE; the worst case is one extra IRQ that
     * finds the ring empty and clears TXEIE again, which is harmless. */
    USART1->CR1 |= USART_CR1_TXEIE;
}

/* printf to the console. Output longer than 159 chars is truncated. Uses
 * 160 bytes of stack. */
void debug_printf(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    /* vsnprintf returns the length it WANTED to write; clamp to what fits */
    if (n > 0) debug_write(buf, (uint32_t)(n < (int)sizeof buf ? n : (int)sizeof buf - 1));
}

/*
 * Backend of LOGE/LOGI/LOGV (debug.h). Formats
 *   "[sssss.mmm] L tag: message\r\n"
 * with the millis() timestamp, then queues it. Messages are cut to fit 192
 * bytes in total; CR LF is always appended.
 */
void debug_log(char level, const char *tag, const char *fmt, ...)
{
    char buf[192];
    uint32_t t = millis();
    int n = snprintf(buf, sizeof buf, "[%5lu.%03lu] %c %s: ",
                     (unsigned long)(t / 1000u), (unsigned long)(t % 1000u), level, tag);
    /* a very long tag: keep room for the message size below to stay > 0 */
    if (n < 0) n = 0;
    if (n > (int)sizeof buf - 3) n = (int)sizeof buf - 3;
    va_list ap;
    va_start(ap, fmt);
    /* leave 2 bytes free for the CR LF added below */
    n += vsnprintf(buf + n, sizeof buf - (size_t)n - 2u, fmt, ap);
    va_end(ap);
    /* clamp after truncation: index of the terminating 0 that vsnprintf wrote */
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
 */
const char *debug_poll_line(void)
{
    if (!s_rx_ready) return 0;
    memcpy(s_line_copy, (const char *)s_rx_line, RX_LINE);
    s_rx_len = 0;          /* safe: the ISR does not touch the line while ready */
    s_rx_ready = 0;        /* hand the RX buffer back to the ISR */
    return s_line_copy;
}

/*
 * Last-resort print, used by ASSERT (debug.h) and the fault handlers in
 * main.c. Never returns. Interrupts are disabled, so it polls TXE itself
 * instead of using the ring; text already in the ring is NOT flushed first.
 */
void debug_assert_fail(const char *file, int line, const char *expr)
{
    __disable_irq();
    /* write synchronously: the IRQ-driven path is off now */
    char buf[160];
    int n = snprintf(buf, sizeof buf, "\r\nASSERT %s:%d: %s\r\n", file, line, expr);
    /* snprintf returns the length it WANTED: clamp it, or a long path +
     * message (the fault handlers' text) would send bytes past buf */
    if (n < 0) n = 0;
    if (n > (int)sizeof buf - 1) n = (int)sizeof buf - 1;
    for (int i = 0; i < n; i++) {
        while (!(USART1->SR & USART_SR_TXE)) { }
        USART1->DR = (uint8_t)buf[i];
    }
    while (!(USART1->SR & USART_SR_TC)) { }     /* last byte fully sent before reset */
    /* Stop here only if a debugger is attached: without one, BKPT escalates to
     * a HardFault, and inside a fault handler that would lock the core up. */
    if (CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) __BKPT(0);
    NVIC_SystemReset();
}

/* printf() retarget for Keil MicroLIB (Options > Target > Use MicroLIB) */
/* Every printf() byte goes through the same non-blocking ring as LOGx.
 * HINT: prefer LOGI over printf in new code: it adds the timestamp and tag
 *       and can be compiled out with LOG_LEVEL. */
int fputc(int c, FILE *f)
{
    (void)f;
    char ch = (char)c;
    debug_write(&ch, 1);
    return c;
}
