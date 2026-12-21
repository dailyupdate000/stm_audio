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
 *
 * Hardware (pins in board.h):
 *   USART2 115200 8N1: PA2 TX -> module RX, PA3 RX <- module TX (AF7);
 *   RTS/CTS on PA1/PA0 only on the PCB (BT_FLOW_CONTROL; PA0 is the user
 *   button on DISC1). Module RESET: PC0 (PCB) / PD8 (DISC1), low = reset.
 *   RX: DMA1 Stream5 Channel4 into a 1 KiB circular buffer, no interrupt;
 *       bt_poll() reads up to the DMA write position (from NDTR).
 *   TX: software ring, sent byte by byte by USART2_IRQHandler (TXE, prio 5).
 *
 * HINT: at 115200 baud the 1 KiB RX ring fills in ~90 ms. If the main loop
 * stalls longer than that (e.g. a long SD operation), unread bytes are
 * overwritten and lines arrive garbled. "bt log on" shows every line.
 * HINT: module never answers ("no answer to 'AT+VER'"): check that the reset
 * pin goes high, the baud rate, TX/RX crossing, and with flow control that
 * the module's RTS (our CTS, PA0) is not stuck high.
 * The console command "bt bridge" connects the PC directly to the module
 * UART, e.g. for Feasycom's PC tools.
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
  #include "gpio.h"
  #include "systime.h"
  #include "debug.h"
  static uint32_t now_ms(void) { return millis(); }
  #define BTLOG(...)  LOGI("bt", __VA_ARGS__)
  #define BTERR(...)  LOGE("bt", __VA_ARGS__)
#endif

/* ------------------------------------------------------------- tuning -- */
#define CMD_TIMEOUT_MS      2000u     /* no OK/ERR within this: give up on the command */
#define REBOOT_WAIT_MS      2500u     /* after a setting that restarts the module      */
#define BOOT_WAIT_MS        1200u     /* after the reset pulse                         */
#define ROUTE_OWN_MS        1500u     /* state changes this soon after our AT+AUDROUTE are ours */
#define KEY_DEDUP_MS        250u      /* +PLAYSTAT and +A2DPSTAT for the same key press */
#define SCAN_TIMEOUT_MS     20000u
#define CONNECT_TIMEOUT_MS  15000u
#define HFP_CHECK_MS        2500u     /* after A2DP connects: connect HFP if the module did not */
#define PING_MS             10000u
#define DEAD_MS             25000u    /* nothing received: reset the module            */
#define MAX_CFG_TRIES       3u

/* ------------------------------------------------------------- buffers -- */
#define RX_SIZE   1024u               /* DMA ring, power of two                         */
#define TX_SIZE   512u                /* UART TX ring (a full ring just waits briefly)  */
#define Q_SIZE    1024u               /* command queue (flags byte + text + NUL each)   */
#define LINE_MAX  128u                /* longest event line we keep (longer: truncated) */
#define CMD_MAX   (16u + REMOTE_MAX_LINE)   /* "AT+GATTSEND=nnn," + message            */

/* command flags (first byte of each queue record) */
#define CF_REBOOT   0x01u             /* the module restarts after this command         */
#define CF_READY    0x02u             /* last configuration command: we are ready       */
#define CF_REMOTE   0x04u             /* data for the phone: drop if it disconnected    */
#define CF_ROUTE    0x08u             /* AT+AUDROUTE: remember when it was sent         */
#define CF_CHECK    0x10u             /* configuration query, see cfg_* below           */
#define CF_BASE     0x80u             /* always set, so the flags byte is never 0       */

/* --------------------------------------------------------------- state -- */
#if !defined(HOST_BUILD)
static uint8_t  s_tx[TX_SIZE];
static volatile uint32_t s_tx_head, s_tx_tail;
#endif
static AB_CCM uint8_t s_q[Q_SIZE];              /* CPU only: core-coupled RAM */
static uint32_t s_q_head, s_q_tail, s_q_drops;

static char     s_cur[CMD_MAX];                 /* command in flight            */
static uint8_t  s_cur_flags;
static uint8_t  s_busy;                         /* waiting for OK / ERR         */
static uint32_t s_cur_t, s_hold_until;

static char     s_line[LINE_MAX];
static uint32_t s_line_n;
static uint32_t s_raw_left;                     /* +GATTDATA payload bytes still to come */
static uint8_t  s_raw_gatt;
static struct remote_decoder s_dec;

static char     s_name[32];
static char     s_ver[40];
static uint8_t  s_ready, s_log;
static uint32_t s_errors, s_last_rx, s_boot_at, s_last_ping;
static uint8_t  s_booting, s_cfg_tries;
static uint8_t  s_check;                        /* index into k_checks during config */
static int32_t  s_check_seen;

/* Bluetooth state as reported by the module */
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
 * checking with "bt log on". */
static const struct { const char *line; uint8_t is_hfp, key; } k_key_lines[] = {
    { 0, 0, 0 }
};

/* Persistent module settings checked at start-up: query, expected value, and
 * the command that sets it. If a value differs it is set and the module is
 * restarted, then the whole configuration runs again (at most MAX_CFG_TRIES). */
static const struct { const char *query, *key; int32_t want; const char *set; } k_checks[] = {
    { "AT+PROFILE", "+PROFILE=", (int32_t)BT_PROFILE, "AT+PROFILE=339" },   /* restarts by itself */
    { "AT+I2SCFG",  "+I2SCFG=",  3,                   "AT+I2SCFG=3" },      /* I2S slave, 48 kHz, 16 bit */
};

#define N_CHECKS ((uint8_t)(sizeof k_checks / sizeof k_checks[0]))

/* ======================================================= small helpers == */
static void emit(uint8_t type, const void *p, uint8_t len)
{
    if (s_handler) s_handler(type, (const uint8_t *)p, len);
}

static int starts(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

/* integer after "KEY=", or -1 */
static int32_t value_after(const char *line, const char *key)
{
    if (!starts(line, key)) return -1;
    const char *p = line + strlen(key);
    if (*p < '0' || *p > '9') return -1;
    return (int32_t)strtol(p, 0, 10);
}

/* n-th comma separated field after '=' (0-based) into out[cap] */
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
 * high; RTSE = our RTS goes high while our receive register is full. */
#if BT_FLOW_CONTROL
  #define BT_FLOW_BITS (USART_CR3_CTSE | USART_CR3_RTSE)
#else
  #define BT_FLOW_BITS 0u
#endif

static uint8_t s_rx[RX_SIZE];                   /* DMA target: must be in SRAM */
static uint32_t s_rx_tail;

/* USART2 + RX DMA setup. USART2 is on APB1 (42 MHz), 16x oversampling, so
 * BRR = PCLK1 / baud, rounded (42e6 / 115200 = 364.6 -> 365: 0.1 % error). */
static void uart_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN;
    gpio_af(PIN_BT_TX, 7, GPIO_SPEED_HIGH);
    gpio_af(PIN_BT_RX, 7, GPIO_PULLUP);
    USART2->CR1 = 0;
    USART2->BRR = (PCLK1_HZ + BT_UART_BAUD / 2u) / BT_UART_BAUD;
    USART2->CR3 = USART_CR3_DMAR | BT_FLOW_BITS;
    USART2->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;

    DMA_Stream_TypeDef *s = DMA1_Stream5;        /* USART2_RX: DMA1 Stream5 Channel4 */
    s->CR &= ~DMA_SxCR_EN;
    while (s->CR & DMA_SxCR_EN) { }
    DMA1->HIFCR = 0x3Du << 6;                    /* clear the stream 5 flags */
    s->PAR = (uint32_t)&USART2->DR;
    s->M0AR = (uint32_t)s_rx;
    s->NDTR = RX_SIZE;
    s->CR = (4u << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_PL_0;
    /* CHSEL = 4, PL = 01 (medium, below the I2S streams), byte-sized transfers,
     * DIR = 00 peripheral -> memory, circular, no interrupts. */
    s->CR |= DMA_SxCR_EN;
    s_rx_tail = 0;
#if BT_FLOW_CONTROL
    gpio_af(PIN_BT_CTS, 7, GPIO_PULLDOWN);       /* pulled low (= "send") if the module does not drive it */
    gpio_af(PIN_BT_RTS, 7, GPIO_SPEED_HIGH);
#endif
    NVIC_SetPriority(USART2_IRQn, 5);
    NVIC_EnableIRQ(USART2_IRQn);
}

/* TX only: send the next byte from the ring; switch TXEIE off when it is
 * empty, otherwise TXE would re-trigger this interrupt forever. */
void USART2_IRQHandler(void)
{
    if ((USART2->CR1 & USART_CR1_TXEIE) && (USART2->SR & USART_SR_TXE)) {
        if (s_tx_tail != s_tx_head) {
            USART2->DR = s_tx[s_tx_tail];
            s_tx_tail = (s_tx_tail + 1u) % TX_SIZE;
        } else {
            USART2->CR1 &= ~USART_CR1_TXEIE;
        }
    }
}

static void module_reset_pulse(void)
{
    gpio_out(PIN_BT_RESET, GPIO_PP);
    gpio_write(PIN_BT_RESET, 0);
    delay_ms(20);                                /* datasheet: low for more than 15 ms */
    gpio_write(PIN_BT_RESET, 1);
}
#endif

/* Copy bytes into the TX ring and start the interrupt. Main loop only:
 * if the ring is full it busy-waits for the ISR (so never call from an ISR). */
static void uart_write(const char *s, uint32_t n)
{
#if defined(HOST_BUILD)
    (void)s; (void)n;
#else
    for (uint32_t i = 0; i < n; i++) {
        uint32_t next = (s_tx_head + 1u) % TX_SIZE;
        while (next == s_tx_tail) { USART2->CR1 |= USART_CR1_TXEIE; }   /* full: wait for the ISR */
        s_tx[s_tx_head] = (uint8_t)s[i];
        s_tx_head = next;
    }
    USART2->CR1 |= USART_CR1_TXEIE;
#endif
}

/* ======================================================= command queue == */
/* Command queue: a byte ring of records [flags | CF_BASE][text...][NUL].
 * Commands are sent strictly one at a time: the next one leaves only after
 * "OK"/"ERR..." for the previous one (or CMD_TIMEOUT_MS). */
static uint32_t q_free(void) { return Q_SIZE - 1u - (s_q_head + Q_SIZE - s_q_tail) % Q_SIZE; }

static int queue_cmd(uint8_t flags, const char *text)
{
    uint32_t n = (uint32_t)strlen(text);
    if (n == 0 || n >= CMD_MAX || n + 2u > q_free()) { s_q_drops++; return -1; }
    s_q[s_q_head] = (uint8_t)(flags | CF_BASE);
    s_q_head = (s_q_head + 1u) % Q_SIZE;
    for (uint32_t i = 0; i <= n; i++) {          /* including the NUL */
        s_q[s_q_head] = (uint8_t)text[i];
        s_q_head = (s_q_head + 1u) % Q_SIZE;
    }
    return 0;
}

static void queue_clear(void) { s_q_head = s_q_tail = 0; s_busy = 0; }

/* Start the next queued command if none is in flight and no reboot hold-off
 * (s_hold_until) is active. Called once per bt_poll(). */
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
    if ((s_cur_flags & CF_REMOTE) && s_gatt != 3u) return;      /* the phone left meanwhile */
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
    queue_cmd(0, "AT+HFPSR=48000");          /* voice at 48 kHz on I2S too: one clock for everything */
    queue_cmd(0, "AT+HFPCFG=1");             /* reconnect after a drop; no echo cancel (practice wants the raw mic) */
    queue_cmd(0, "AT+AUTOCONN=0");           /* the STM32 decides when to connect (setting bt_auto_connect) */
    queue_cmd(0, "AT+TPMODE=0");             /* keep AT commands working while the phone is connected */
    snprintf(b, sizeof b, "AT+NAME=%s,0", s_name);   queue_cmd(0, b);
    snprintf(b, sizeof b, "AT+LENAME=%s,0", s_name); queue_cmd(0, b);
    queue_cmd(0, "AT+A2DPSTAT");             /* sync our state with the module's */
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

/* the CF_CHECK query finished: compare and go on */
static void cfg_check_done(void)
{
    if (s_check_seen != k_checks[s_check].want && s_cfg_tries < MAX_CFG_TRIES) {
        BTLOG("%s is %ld, setting %s", k_checks[s_check].query, (long)s_check_seen, k_checks[s_check].set);
        s_cfg_tries++;
        if (s_check == 0) queue_cmd(CF_REBOOT, k_checks[s_check].set);        /* PROFILE restarts by itself */
        else { queue_cmd(0, k_checks[s_check].set); queue_cmd(CF_REBOOT, "AT+REBOOT"); }
        s_check = 0xFF;                                                     /* config restarts after the reboot */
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

/* Ask the module for the audio route that matches the wanted mode. */
static void apply_route(void)
{
    if (s_a2dp < 3u && s_hfp < 3u) return;                  /* nothing connected */
    uint8_t want = s_mode_want == LINK_MODE_HFP ? 2u : s_mode_want == LINK_MODE_A2DP ? 1u : 0u;
    if (want == s_audmode) return;
    if (s_audmode != 0u && want != 0u) queue_cmd(CF_ROUTE, "AT+AUDROUTE=0");   /* the guide always starts from 0 */
    queue_cmd(CF_ROUTE, want == 2u ? "AT+AUDROUTE=2" : want == 1u ? "AT+AUDROUTE=1" : "AT+AUDROUTE=0");
    /* Remember what we asked for. "+AUDMODE=<n>" (sent by some firmware
     * versions, not listed in AT manual 6.2) overwrites it when it comes. */
    s_audmode = want;
}

static int route_is_ours(void) { return now_ms() - s_route_t < ROUTE_OWN_MS; }

static void key(uint8_t is_hfp, uint8_t code)
{
    uint32_t now = now_ms();
    if (now - s_key_t < KEY_DEDUP_MS) return;               /* +PLAYSTAT and +A2DPSTAT of one press */
    s_key_t = now;
    if (is_hfp) { emit(BT_EVT_HFP_KEY, &code, 1); }
    else { uint8_t p[2] = { code, 1 }; emit(BT_EVT_AVRC_KEY, p, 2); }   /* the app ends the press itself */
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
    if (!strcmp(line, "+SCAN=E")) {                         /* scan finished */
        s_scanning = 0;
        uint8_t found = s_best_mac[0] != 0;
        if (found) {
            char b[32];
            snprintf(b, sizeof b, "AT+A2DPCONN=%s", s_best_mac);
            queue_cmd(0, b);                                /* HFP and AVRCP follow automatically */
            s_connecting = 1;
            s_connect_t = now_ms();
        }
        emit(BT_EVT_SCAN_DONE, &found, 1);
        return;
    }
    /* +SCAN=<idx>,<rssi>,<addr type>,<MAC>,<name>,<class of device> */
    int rssi = field(line, 1, f, sizeof f) ? atoi(f) : -127;
    char mac[16], cod[12];
    if (!field(line, 3, mac, sizeof mac) || strlen(mac) != 12u || !field(line, 5, cod, sizeof cod)) return;
    uint32_t c = (uint32_t)strtoul(cod, 0, 16);
    uint32_t major = (c >> 8) & 0x1Fu;                      /* Bluetooth assigned numbers: 4 = Audio/Video */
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

    /* ---- answers to the command in flight ---- */
    if (!strcmp(line, "OK") || starts(line, "ERR")) {
        if (!s_busy) return;
        s_busy = 0;
        if (line[0] == 'E') { s_errors++; BTERR("'%s' -> %s", s_cur, line); }
        if (s_cur_flags & CF_REBOOT) { s_hold_until = now_ms() + REBOOT_WAIT_MS; s_booting = 1; s_boot_at = s_hold_until; }
        if (s_cur_flags & CF_CHECK) cfg_check_done();
        if (s_cur_flags & CF_READY) {
            s_ready = 1;
            s_cfg_tries = 0;
            s_last_ping = now_ms();                         /* the state was just read */
            BTLOG("module ready: %s", s_ver[0] ? s_ver : "(no version)");
            emit(BT_EVT_READY, s_ver, (uint8_t)strlen(s_ver));
            apply_route();
        }
        return;
    }

    /* ---- values asked for by the configuration ---- */
    if (s_busy && (s_cur_flags & CF_CHECK) && s_check < N_CHECKS && starts(line, k_checks[s_check].key)) {
        s_check_seen = value_after(line, k_checks[s_check].key);
        return;
    }
    if (starts(line, "+VER=")) { strncpy(s_ver, line + 5, sizeof s_ver - 1u); return; }
    if (starts(line, "+PWRSTAT=1") && !s_booting) {     /* restarted on its own (brown-out, crash) */
        BTERR("module restarted: configuring again");
        queue_clear();
        s_a2dp = s_hfp = s_hfp_audio = s_gatt = s_audmode = 0;
        s_ready = 0;
        s_booting = 1;                                  /* AT manual 4.1.1: no commands while it boots */
        s_boot_at = now_ms() + BOOT_WAIT_MS;
        report_state();
        return;
    }
    if (starts(line, "+SCAN=")) { on_scan_line(line); report_state(); return; }

    /* ---- connection states ---- */
    int32_t v;
    if ((v = value_after(line, "+A2DPSTAT=")) >= 0) {
        uint8_t was = s_a2dp;
        s_a2dp = (uint8_t)v;
        if (v >= 3 && was < 3) { s_connecting = 0; s_a2dp_up_t = now_ms(); s_hfp_checked = 0; apply_route(); }
        if (was == 5u && v == 4 && s_mode_want == LINK_MODE_A2DP && !route_is_ours()) key(0, AVRC_KEY_PAUSE);
        if (was == 4u && v == 5 && !route_is_ours()) key(0, AVRC_KEY_PLAY);
        if (v < 3 && was >= 3) s_audmode = s_hfp >= 3u ? s_audmode : 0u;
    } else if ((v = value_after(line, "+HFPSTAT=")) >= 0) {
        s_hfp = (uint8_t)(v >= 3 ? 3 : v);                  /* 4..10 are call states: still "connected" */
        if (v >= 3) s_connecting = 0;
    } else if ((v = value_after(line, "+HFPAUDIO=")) >= 0) {
        uint8_t was = s_hfp_audio;
        s_hfp_audio = (uint8_t)(v != 0);
        if (was && !v && s_mode_want == LINK_MODE_HFP && !route_is_ours()) {
            key(1, HFP_KEY_HANGUP);                         /* headset button ended the "call" */
            s_reopen_voice = 1;                             /* practice still needs the mic */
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
        if (!s_log && line[0] == '+') BTLOG("unhandled: %s", line);   /* for bring-up: see docs/bt_module.md */
        return;
    }
    report_state();
}

/* Line assembler, fed one received byte at a time. Lines end with "\r\n";
 * after a "+GATTDATA=<n>," / "+SPPDATA=<n>," header the next n bytes are raw
 * payload and are counted down in s_raw_left instead of being parsed. */
static void rx_byte(char c)
{
    if (s_raw_left) {                                       /* +GATTDATA payload */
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
    else s_line_n = LINE_MAX - 1u;                          /* keep the start of an over-long line */
    /* "+GATTDATA=<len>," or "+SPPDATA=<len>,": the next <len> bytes are data,
     * which may contain any character, so they bypass the line assembler. */
    if (c == ',') {
        s_line[s_line_n] = 0;
        int gatt = starts(s_line, "+GATTDATA="), spp = starts(s_line, "+SPPDATA=");
        if (gatt || spp) {
            const char *num = strchr(s_line, '=') + 1;
            const char *comma = strchr(num, ',');
            if (comma == s_line + s_line_n - 1) {           /* this ',' ends the length field */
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
 * Also called by bt_poll() when the module has been silent for DEAD_MS. */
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
 * next command. Never blocks (except a full TX ring). `handler` gets events. */
void bt_poll(bt_event_fn handler)
{
    s_handler = handler;
    uint32_t now = now_ms();
#if !defined(HOST_BUILD)
    uint32_t head = RX_SIZE - DMA1_Stream5->NDTR;            /* DMA write position */
    /* NDTR counts down from RX_SIZE; it reloads to RX_SIZE at the wrap, hence the check */
    if (head >= RX_SIZE) head = 0;
    while (s_rx_tail != head) {
        char c = (char)s_rx[s_rx_tail];
        s_rx_tail = (s_rx_tail + 1u) & (RX_SIZE - 1u);
        rx_byte(c);
    }
    /* Overrun (byte lost before the DMA took it): reading SR then DR clears ORE,
     * the lost byte itself cannot be recovered. */
    if (USART2->SR & USART_SR_ORE) (void)USART2->DR;
#endif
    if (s_booting && (int32_t)(now - s_boot_at) >= 0) {       /* reset or reboot finished */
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
    /* timeouts of scan / connect */
    if (s_scanning && now - s_scan_t > SCAN_TIMEOUT_MS) { queue_cmd(0, "AT+SCAN=0"); s_scanning = 0; uint8_t f = 0; emit(BT_EVT_SCAN_DONE, &f, 1); report_state(); }
    if (s_connecting && now - s_connect_t > CONNECT_TIMEOUT_MS) { s_connecting = 0; report_state(); }
    /* HFP did not come up with A2DP: connect it ourselves (the headset mic needs it) */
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
    queue_cmd(0, "AT+SCAN=1");                              /* 1 = Classic (BR/EDR) devices */
    report_state();
}

void bt_connect_last(void)
{
    queue_cmd(0, "AT+A2DPCONN");                            /* no address: the last device */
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
        queue_cmd(CF_ROUTE, "AT+AUDROUTE=0");           /* re-start the (paused) music route */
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
 * the board must be reset to leave. */
void bt_bridge(void)
{
#if !defined(HOST_BUILD)
    LOGI("bt", "bridge: debug UART <-> module UART at %u baud. Reset the board to leave.", (unsigned)BT_UART_BAUD);
    delay_ms(100);                                           /* let the log drain */
    __disable_irq();
    DMA1_Stream5->CR &= ~DMA_SxCR_EN;
    USART2->CR3 = BT_FLOW_BITS;
    USART1->CR1 &= ~(USART_CR1_RXNEIE | USART_CR1_TXEIE);
    for (;;) {
        if (USART1->SR & USART_SR_RXNE) { uint8_t b = (uint8_t)USART1->DR; while (!(USART2->SR & USART_SR_TXE)) { } USART2->DR = b; }
        if (USART2->SR & USART_SR_RXNE) { uint8_t b = (uint8_t)USART2->DR; while (!(USART1->SR & USART_SR_TXE)) { } USART1->DR = b; }
        if (USART1->SR & USART_SR_ORE) (void)USART1->DR;
        if (USART2->SR & USART_SR_ORE) (void)USART2->DR;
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
