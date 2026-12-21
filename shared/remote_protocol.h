/*
 * remote_protocol.h  --  Audio Buddy <-> phone / smartwatch remote protocol
 *
 * Who talks to whom
 *
 *   phone / watch app  <--BLE-->  FSC-BT1036 module  <--UART AT-->  STM32
 *
 *   The Bluetooth module (Feasycom FSC-BT1036C, Bluetooth only, no Wi-Fi)
 *   offers a fixed "transparent" BLE service (docs/bt_module.md):
 *     service 0xFFF0, write characteristic 0xFFF2 (app -> module),
 *     notify characteristic 0xFFF1 (module -> app).
 *   Bytes the app writes arrive at the STM32 as "+GATTDATA=<len>,<bytes>";
 *   the STM32 sends bytes to the app with "AT+GATTSEND=<len>,<bytes>".
 *   The module does not care what the bytes are. This header defines them.
 *
 * Message format: one line of ASCII text per message
 *
 *     <T><payload as hex, 2 chars per byte><checksum, 2 hex chars>;
 *
 *   T         one letter, enum remote_msg below
 *   payload   the packed struct for that type, little endian
 *   checksum  (T + sum of the payload bytes) & 0xFF
 *
 *   Example: "C054B00" + checksum + ";" = remote command 5 (speed) arg 75.
 *
 *   The message ends with ';'. A '\n' is also accepted as the end (handy
 *   when typing messages by hand in a BLE test app), but the device always
 *   sends ';': its messages travel inside an AT command line
 *   ("AT+GATTSEND=<len>,<message>\r\n"), where a line break would end
 *   the command early.
 *
 *   Why hex text and not raw binary? The AT command set describes GATT data
 *   as "UTF8", and the STM32 reads the module's output line by line. Hex
 *   never contains a 0x00, ',', ';', '\r' or '\n', so it passes through every
 *   layer unchanged. The cost (2x size) does not matter at these data rates:
 *   the largest message, the practice result, is 320 characters.
 *
 *   A long message may arrive in several BLE packets (20 bytes each with the
 *   default MTU). Both sides collect characters until ';'.
 *
 * Shared by: firmware/stm32 (Keil) and, as documentation of the format,
 * tools/ble_remote/index.html (JavaScript copy of the same constants) and
 * docs/ble_gatt.md. Change all three together and bump the version.
 */
#ifndef REMOTE_PROTOCOL_H
#define REMOTE_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

/* Version history
 *   1  ESP32 co-processor, custom GATT service (firmware 1.0)
 *   2  + practice result, RC_GAP_MODE, RC_REVIEW, RC_PITCH_VIEW (firmware 1.1)
 *   3  Feasycom FSC-BT1036 transparent service, hex text lines (firmware 2.0).
 *      The structs and command numbers are unchanged from v2.            */
#define REMOTE_PROTOCOL_VERSION 3u

/* BLE transparent service of the FSC-BT1036 (application guide, section
 * "GATT"). 16-bit UUIDs on the Bluetooth base UUID. */
#define BLE_UUID16_SERVICE      0xFFF0u
#define BLE_UUID16_NOTIFY       0xFFF1u     /* module -> app */
#define BLE_UUID16_WRITE        0xFFF2u     /* app -> module */

/* ---------- Message types (first letter of a line) ----------------------- */
enum remote_msg {
    MSG_COMMAND = 'C',          /* app -> device: struct link_remote_cmd        */
    MSG_HELLO   = 'H',          /* app -> device: no payload. The device answers
                                   with 'V', then 'S' and the last 'R'          */
    MSG_VERSION = 'V',          /* device -> app: u8 protocol version,
                                   u8 firmware major, u8 firmware minor         */
    MSG_STATUS  = 'S',          /* device -> app: struct link_status            */
    MSG_ALERT   = 'A',          /* device -> app: struct link_alert             */
    MSG_RESULT  = 'R',          /* device -> app: struct link_result            */
};

#define REMOTE_MAX_PAYLOAD  160u                     /* >= largest struct       */
#define REMOTE_MAX_LINE     (1u + 2u * REMOTE_MAX_PAYLOAD + 2u + 1u)

/* Remote commands. Shared by BLE smartwatch control, the debug console and
 * the internal UI so every input path maps to exactly one action. */
enum remote_cmd {
    RC_NONE         = 0,
    RC_PLAY_PAUSE   = 1,
    RC_STOP         = 2,
    RC_NEXT         = 3,
    RC_PREV         = 4,
    RC_SPEED_SET    = 5,        /* arg = speed x100, 50..200                        */
    RC_SPEED_UP     = 6,
    RC_SPEED_DOWN   = 7,
    RC_VOLUME_SET   = 8,        /* arg = 0..100 %                                   */
    RC_AB_REPEAT    = 9,        /* set A, set B, clear (cycles)                     */
    RC_PRACTICE     = 10,       /* start/stop shadowing practice on current phrase  */
    RC_RECORD       = 11,       /* start/stop free recording                        */
    RC_VIB_TIMER    = 12,       /* arg = minutes, 0 = off (interval reminder)       */
    RC_SEEK_REL     = 13,       /* arg = seconds, signed                            */
    RC_REPLAY_ERROR = 14,       /* replay the next phrase part marked as incorrect  */
    RC_BOOKMARK     = 15,       /* save bookmark at current position                */
    RC_GAP_MODE     = 16,       /* arg 0 = off, 1 = on, other = toggle: pause after
                                   each phrase so the listener can repeat it        */
    RC_REVIEW       = 17,       /* practise the most urgent phrase of the review list */
    RC_PITCH_VIEW   = 18,       /* practice result: toggle words / melody view      */
    RC_COUNT
};

#if defined(__GNUC__) || defined(__clang__) || defined(__ARMCC_VERSION)
#define LINK_PACKED __attribute__((packed))
#else
#define LINK_PACKED
#endif

struct LINK_PACKED link_remote_cmd {
    uint8_t cmd;                /* enum remote_cmd                                  */
    int16_t arg;
};

/* Player status, sent about once a second while something changes. */
struct LINK_PACKED link_status {
    uint8_t  play_state;        /* 0 stopped, 1 playing, 2 paused, 3 recording, 4 practice */
    uint8_t  battery_pct;
    uint16_t speed_x100;
    uint16_t volume_pct;
    uint32_t position_ms;
    uint32_t duration_ms;
    uint8_t  last_score;        /* practice score 0..100, 255 = none                */
    uint8_t  vib_timer_min;     /* 0 = off                                          */
    char     title[32];         /* current file name, UTF-8, NUL terminated         */
};

/* Alert: the watch should vibrate and show the text. */
enum alert_kind {
    ALERT_TIMER         = 1,    /* vibration timer fired                            */
    ALERT_PRACTICE      = 2,    /* practice result ready                            */
    ALERT_LOW_BATTERY   = 3,
    ALERT_TRACK_END     = 4,
};
struct LINK_PACKED link_alert {
    uint8_t  kind;              /* enum alert_kind                                  */
    uint8_t  pattern;           /* vibration pattern id (see vibra.h on STM32)      */
    uint16_t value;             /* e.g. score, minutes                              */
    char     text[32];          /* short message for the watch screen               */
};

/* Detailed practice result, sent once after every analysed attempt.
 *
 *   timeline: the reference phrase cut into 64 equal bins, one 4-bit
 *             enum cmp_kind per bin (0 ok, 1 wrong, 2 missing, 3 extra,
 *             4 pause), two bins per byte, low nibble first.
 *   seg[]   : the wrong parts, times relative to the start of the phrase.
 *   melody  : pitch contour of the reference and of the user (aligned to the
 *             reference time), 32 bins, in half-semitones relative to each
 *             speaker's own median pitch; LINK_PITCH_NONE = unvoiced bin.  */
#define LINK_RESULT_BINS     64u
#define LINK_MELODY_BINS     32u
#define LINK_RESULT_SEGS     8u
#define LINK_PITCH_NONE      (-128)

struct LINK_PACKED link_result_seg {
    uint16_t ref_start_ms;
    uint16_t ref_end_ms;
    uint8_t  kind;              /* 1 wrong, 2 missing, 3 extra                      */
    uint8_t  severity;          /* 1 light .. 3 strong                              */
};
struct LINK_PACKED link_result {
    uint8_t  status;            /* 0 ok, 1 no voice heard, 2 no speech in reference */
    uint8_t  score;             /* 0..100                                           */
    uint8_t  n_seg;             /* valid entries in seg[]                           */
    uint8_t  pitch_score;       /* 0..100 melody similarity, 255 = not measured     */
    int8_t   end_ref;           /* sentence ending of the original: -1 falls, 0 flat, +1 rises */
    int8_t   end_user;          /* the same for the user                            */
    uint16_t user_speed_x100;   /* how fast the user spoke, x100 (100 = same speed) */
    uint32_t phrase_start_ms;   /* position of the phrase in the file               */
    uint16_t phrase_len_ms;
    uint8_t  timeline[LINK_RESULT_BINS / 2u];
    struct link_result_seg seg[LINK_RESULT_SEGS];
    int8_t   melody_ref[LINK_MELODY_BINS];
    int8_t   melody_user[LINK_MELODY_BINS];
};

/* ---------- Encoder / decoder (header-only, no library needed) ----------- */

static inline char remote_hex_digit(uint8_t v) { return (char)(v < 10u ? '0' + v : 'A' + v - 10u); }

static inline int remote_hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Build one message (with the trailing ';') into out[cap].
 * Returns its length, or 0 if it does not fit. No NUL is added. */
static inline size_t remote_encode(char type, const void *payload, size_t len, char *out, size_t cap)
{
    const uint8_t *p = (const uint8_t *)payload;
    size_t n = 1u + 2u * len + 3u;
    if (len > REMOTE_MAX_PAYLOAD || n > cap) return 0;
    uint8_t sum = (uint8_t)type;
    size_t o = 0;
    out[o++] = type;
    for (size_t i = 0; i < len; i++) {
        out[o++] = remote_hex_digit((uint8_t)(p[i] >> 4));
        out[o++] = remote_hex_digit((uint8_t)(p[i] & 15u));
        sum = (uint8_t)(sum + p[i]);
    }
    out[o++] = remote_hex_digit((uint8_t)(sum >> 4));
    out[o++] = remote_hex_digit((uint8_t)(sum & 15u));
    out[o++] = ';';
    return o;
}

/* Collects characters (they may come in pieces) into messages. */
struct remote_decoder {
    char     line[REMOTE_MAX_LINE];
    uint16_t n;
    uint8_t  overflow;          /* current line too long: drop it at '\n'           */
    char     type;              /* result of the last complete message              */
    uint8_t  payload[REMOTE_MAX_PAYLOAD];
    uint16_t len;
    uint32_t errors;            /* bad hex, bad checksum, too long                  */
};

static inline void remote_decoder_init(struct remote_decoder *d)
{
    d->n = 0; d->overflow = 0; d->type = 0; d->len = 0; d->errors = 0;
}

/* Feed one character. Returns 1 when d->type / d->payload / d->len hold a
 * complete, checked message. '\r' and spaces are ignored; ';' or '\n'
 * ends a message. */
static inline int remote_decoder_feed(struct remote_decoder *d, char c)
{
    if (c == '\r' || c == ' ') return 0;
    if (c != ';' && c != '\n') {
        if (d->n < sizeof d->line) d->line[d->n++] = c;
        else d->overflow = 1;
        return 0;
    }
    uint16_t n = d->n;
    int bad = d->overflow || n < 3u || ((n - 3u) & 1u);
    d->n = 0;
    d->overflow = 0;
    if (n == 0) return 0;                                   /* empty line */
    if (bad) { d->errors++; return 0; }
    uint8_t sum = (uint8_t)d->line[0];
    uint16_t len = (uint16_t)((n - 3u) / 2u);
    for (uint16_t i = 0; i <= len; i++) {                   /* payload + checksum byte */
        int hi = remote_hex_value(d->line[1u + 2u * i]), lo = remote_hex_value(d->line[2u + 2u * i]);
        if (hi < 0 || lo < 0) { d->errors++; return 0; }
        uint8_t v = (uint8_t)(hi * 16 + lo);
        if (i < len) { d->payload[i] = v; sum = (uint8_t)(sum + v); }
        else if (v != sum) { d->errors++; return 0; }
    }
    d->type = d->line[0];
    d->len = len;
    return 1;
}

#endif /* REMOTE_PROTOCOL_H */
