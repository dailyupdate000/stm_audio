/*
 * remote_protocol.h  --  Audio Buddy <-> phone / smartwatch remote protocol
 * remote_protocol.h  ——  Audio Buddy <-> 手机 / 智能手表 遥控协议
 *
 * Who talks to whom
 * 谁与谁通信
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
 *   蓝牙模块（Feasycom FSC-BT1036C，仅蓝牙，无 Wi-Fi）提供一个固定的
 *   "透传"（transparent）BLE 服务（docs/bt_module.md）：
 *     服务 0xFFF0，写特征 0xFFF2（App -> 模块），
 *     通知特征 0xFFF1（模块 -> App）。
 *   App 写入的字节以 "+GATTDATA=<len>,<bytes>" 的形式到达 STM32；
 *   STM32 用 "AT+GATTSEND=<len>,<bytes>" 向 App 发送字节。
 *   模块不关心这些字节是什么。本头文件定义了它们。
 *
 * Message format: one line of ASCII text per message
 * 消息格式：每条消息一行 ASCII 文本
 *
 *     <T><payload as hex, 2 chars per byte><checksum, 2 hex chars>;
 *
 *   T         one letter, enum remote_msg below
 *   payload   the packed struct for that type, little endian
 *   checksum  (T + sum of the payload bytes) & 0xFF
 *
 *   （<T><以十六进制表示的载荷，每字节 2 个字符><校验和，2 个十六进制字符>;）
 *   T         一个字母，见下方 enum remote_msg
 *   payload   该类型对应的紧凑（packed）结构体，小端序
 *   checksum  （T + 载荷各字节之和）& 0xFF
 *
 *   Example: "C054B00" + checksum + ";" = remote command 5 (speed) arg 75.
 *   示例："C054B00" + 校验和 + ";" = 遥控命令 5（速度），参数 75。
 *
 *   The message ends with ';'. A '\n' is also accepted as the end (handy
 *   when typing messages by hand in a BLE test app), but the device always
 *   sends ';': its messages travel inside an AT command line
 *   ("AT+GATTSEND=<len>,<message>\r\n"), where a line break would end
 *   the command early.
 *   消息以 ';' 结尾。'\n' 也被接受为结尾（在 BLE 测试 App 中手动输入消息时
 *   很方便），但设备总是发送 ';'：它的消息嵌在一条 AT 命令行中传输
 *   （"AT+GATTSEND=<len>,<message>\r\n"），换行符会使命令提前结束。
 *
 *   Why hex text and not raw binary? The AT command set describes GATT data
 *   as "UTF8", and the STM32 reads the module's output line by line. Hex
 *   never contains a 0x00, ',', ';', '\r' or '\n', so it passes through every
 *   layer unchanged. The cost (2x size) does not matter at these data rates:
 *   the largest message, the practice result, is 320 characters.
 *   为什么用十六进制文本而不是原始二进制？AT 命令集把 GATT 数据描述为
 *   "UTF8"，而 STM32 是逐行读取模块输出的。十六进制中永远不会出现 0x00、
 *   ','、';'、'\r' 或 '\n'，因此能原样穿过每一层。代价（2 倍大小）在这样的
 *   数据速率下无关紧要：最大的消息——练习结果——也只有 320 个字符。
 *
 *   A long message may arrive in several BLE packets (20 bytes each with the
 *   default MTU). Both sides collect characters until ';'.
 *   一条长消息可能分成多个 BLE 包到达（默认 MTU 下每包 20 字节）。双方都会
 *   一直收集字符，直到遇到 ';'。
 *
 * Shared by: firmware/stm32 (Keil) and, as documentation of the format,
 * tools/ble_remote/index.html (JavaScript copy of the same constants) and
 * docs/ble_gatt.md. Change all three together and bump the version.
 * 共用者：firmware/stm32（Keil），以及作为格式文档的
 * tools/ble_remote/index.html（相同常量的 JavaScript 副本）和
 * docs/ble_gatt.md。三者须同时修改，并提升版本号。
 */
#ifndef REMOTE_PROTOCOL_H
#define REMOTE_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

/* Version history
 *   1  ESP32 co-processor, custom GATT service (firmware 1.0)
 *   2  + practice result, RC_GAP_MODE, RC_REVIEW, RC_PITCH_VIEW (firmware 1.1)
 *   3  Feasycom FSC-BT1036 transparent service, hex text lines (firmware 2.0).
 *      The structs and command numbers are unchanged from v2.
 * 版本历史
 *   1  ESP32 协处理器，自定义 GATT 服务（固件 1.0）
 *   2  + 练习结果、RC_GAP_MODE、RC_REVIEW、RC_PITCH_VIEW（固件 1.1）
 *   3  Feasycom FSC-BT1036 透传服务，十六进制文本行（固件 2.0）。
 *      结构体和命令编号与 v2 相同。                                       */
#define REMOTE_PROTOCOL_VERSION 3u

/* BLE transparent service of the FSC-BT1036 (application guide, section
 * "GATT"). 16-bit UUIDs on the Bluetooth base UUID.
 * FSC-BT1036 的 BLE 透传服务（应用指南，"GATT" 一节）。基于蓝牙基础 UUID
 * 的 16 位 UUID。 */
#define BLE_UUID16_SERVICE      0xFFF0u
#define BLE_UUID16_NOTIFY       0xFFF1u     /* module -> app / 模块 -> App */
#define BLE_UUID16_WRITE        0xFFF2u     /* app -> module / App -> 模块 */

/* ---------- Message types (first letter of a line) ----------------------- */
/* ---------- 消息类型（一行的第一个字母） ---------- */
enum remote_msg {
    MSG_COMMAND = 'C',          /* app -> device: struct link_remote_cmd        / App -> 设备：struct link_remote_cmd */
    MSG_HELLO   = 'H',          /* app -> device: no payload. The device answers
                                   with 'V', then 'S' and the last 'R'
                                   / App -> 设备：无载荷。设备依次回复 'V'、'S'
                                   和最近一次的 'R'                             */
    MSG_VERSION = 'V',          /* device -> app: u8 protocol version,
                                   u8 firmware major, u8 firmware minor
                                   / 设备 -> App：u8 协议版本，u8 固件主版本号，
                                   u8 固件次版本号                              */
    MSG_STATUS  = 'S',          /* device -> app: struct link_status            / 设备 -> App：struct link_status */
    MSG_ALERT   = 'A',          /* device -> app: struct link_alert             / 设备 -> App：struct link_alert */
    MSG_RESULT  = 'R',          /* device -> app: struct link_result            / 设备 -> App：struct link_result */
};

#define REMOTE_MAX_PAYLOAD  160u                     /* >= largest struct       / >= 最大的结构体 */
#define REMOTE_MAX_LINE     (1u + 2u * REMOTE_MAX_PAYLOAD + 2u + 1u)

/* Remote commands. Shared by BLE smartwatch control, the debug console and
 * the internal UI so every input path maps to exactly one action.
 * 遥控命令。由 BLE 智能手表控制、调试控制台和内部 UI 共用，使每条输入路径
 * 都恰好对应一个动作。 */
enum remote_cmd {
    RC_NONE         = 0,
    RC_PLAY_PAUSE   = 1,
    RC_STOP         = 2,
    RC_NEXT         = 3,
    RC_PREV         = 4,
    RC_SPEED_SET    = 5,        /* arg = speed x100, 50..200                        / arg = 速度 x100，50..200 */
    RC_SPEED_UP     = 6,
    RC_SPEED_DOWN   = 7,
    RC_VOLUME_SET   = 8,        /* arg = 0..100 %                                   */
    RC_AB_REPEAT    = 9,        /* set A, set B, clear (cycles)                     / 设 A 点、设 B 点、清除（循环切换） */
    RC_PRACTICE     = 10,       /* start/stop shadowing practice on current phrase  / 对当前短语开始/停止影子跟读练习 */
    RC_RECORD       = 11,       /* start/stop free recording                        / 开始/停止自由录音 */
    RC_VIB_TIMER    = 12,       /* arg = minutes, 0 = off (interval reminder)       / arg = 分钟数，0 = 关闭（定时振动提醒） */
    RC_SEEK_REL     = 13,       /* arg = seconds, signed                            / arg = 秒数，有符号 */
    RC_REPLAY_ERROR = 14,       /* replay the next phrase part marked as incorrect  / 重放下一个被标记为错误的短语片段 */
    RC_BOOKMARK     = 15,       /* save bookmark at current position                / 在当前位置保存书签 */
    RC_GAP_MODE     = 16,       /* arg 0 = off, 1 = on, other = toggle: pause after
                                   each phrase so the listener can repeat it
                                   / arg 0 = 关，1 = 开，其他 = 切换：每个短语后
                                   暂停，让听者可以跟着重复                         */
    RC_REVIEW       = 17,       /* practise the most urgent phrase of the review list / 练习复习列表中最紧急的短语 */
    RC_PITCH_VIEW   = 18,       /* practice result: toggle words / melody view      / 练习结果：在单词 / 旋律视图间切换 */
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
/* 播放器状态，在有变化期间大约每秒发送一次。 */
struct LINK_PACKED link_status {
    uint8_t  play_state;        /* 0 stopped, 1 playing, 2 paused, 3 recording, 4 practice / 0 停止，1 播放，2 暂停，3 录音，4 练习 */
    uint8_t  battery_pct;
    uint16_t speed_x100;
    uint16_t volume_pct;
    uint32_t position_ms;
    uint32_t duration_ms;
    uint8_t  last_score;        /* practice score 0..100, 255 = none                / 练习得分 0..100，255 = 无 */
    uint8_t  vib_timer_min;     /* 0 = off                                          / 0 = 关闭 */
    char     title[32];         /* current file name, UTF-8, NUL terminated         / 当前文件名，UTF-8，以 NUL 结尾 */
};

/* Alert: the watch should vibrate and show the text. */
/* 提醒：手表应振动并显示文本。 */
enum alert_kind {
    ALERT_TIMER         = 1,    /* vibration timer fired                            / 振动定时器触发 */
    ALERT_PRACTICE      = 2,    /* practice result ready                            / 练习结果已就绪 */
    ALERT_LOW_BATTERY   = 3,
    ALERT_TRACK_END     = 4,
};
struct LINK_PACKED link_alert {
    uint8_t  kind;              /* enum alert_kind                                  */
    uint8_t  pattern;           /* vibration pattern id (see vibra.h on STM32)      / 振动模式 id（见 STM32 上的 vibra.h） */
    uint16_t value;             /* e.g. score, minutes                              / 例如得分、分钟数 */
    char     text[32];          /* short message for the watch screen               / 显示在手表屏幕上的简短消息 */
};

/* Detailed practice result, sent once after every analysed attempt.
 *
 *   timeline: the reference phrase cut into 64 equal bins, one 4-bit
 *             enum cmp_kind per bin (0 ok, 1 wrong, 2 missing, 3 extra,
 *             4 pause), two bins per byte, low nibble first.
 *   seg[]   : the wrong parts, times relative to the start of the phrase.
 *   melody  : pitch contour of the reference and of the user (aligned to the
 *             reference time), 32 bins, in half-semitones relative to each
 *             speaker's own median pitch; LINK_PITCH_NONE = unvoiced bin.
 *
 * 详细的练习结果，每次分析完一次跟读后发送一次。
 *
 *   timeline：把参考短语等分为 64 个区间（bin），每个区间一个 4 位的
 *             enum cmp_kind（0 正确，1 错误，2 缺失，3 多余，4 停顿），
 *             每字节两个区间，低半字节在前。
 *   seg[]   ：错误部分，时间相对于短语开头。
 *   melody  ：参考和用户的音高轮廓（已对齐到参考时间），32 个区间，单位为
 *             相对于各说话人自身音高中位数的半个半音；LINK_PITCH_NONE =
 *             清音（无声）区间。                                            */
#define LINK_RESULT_BINS     64u
#define LINK_MELODY_BINS     32u
#define LINK_RESULT_SEGS     8u
#define LINK_PITCH_NONE      (-128)

struct LINK_PACKED link_result_seg {
    uint16_t ref_start_ms;
    uint16_t ref_end_ms;
    uint8_t  kind;              /* 1 wrong, 2 missing, 3 extra                      / 1 错误，2 缺失，3 多余 */
    uint8_t  severity;          /* 1 light .. 3 strong                              / 1 轻微 .. 3 严重 */
};
struct LINK_PACKED link_result {
    uint8_t  status;            /* 0 ok, 1 no voice heard, 2 no speech in reference / 0 正常，1 没听到声音，2 参考中没有语音 */
    uint8_t  score;             /* 0..100                                           */
    uint8_t  n_seg;             /* valid entries in seg[]                           / seg[] 中的有效条目数 */
    uint8_t  pitch_score;       /* 0..100 melody similarity, 255 = not measured     / 0..100 旋律相似度，255 = 未测量 */
    int8_t   end_ref;           /* sentence ending of the original: -1 falls, 0 flat, +1 rises / 原句句尾：-1 下降，0 平，+1 上扬 */
    int8_t   end_user;          /* the same for the user                            / 用户的同一指标 */
    uint16_t user_speed_x100;   /* how fast the user spoke, x100 (100 = same speed) / 用户语速，x100（100 = 速度相同） */
    uint32_t phrase_start_ms;   /* position of the phrase in the file               / 短语在文件中的位置 */
    uint16_t phrase_len_ms;
    uint8_t  timeline[LINK_RESULT_BINS / 2u];
    struct link_result_seg seg[LINK_RESULT_SEGS];
    int8_t   melody_ref[LINK_MELODY_BINS];
    int8_t   melody_user[LINK_MELODY_BINS];
};

/* ---------- Encoder / decoder (header-only, no library needed) ----------- */
/* ---------- 编码器 / 解码器（仅头文件，无需库） ---------- */

static inline char remote_hex_digit(uint8_t v) { return (char)(v < 10u ? '0' + v : 'A' + v - 10u); }

static inline int remote_hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Build one message (with the trailing ';') into out[cap].
 * Returns its length, or 0 if it does not fit. No NUL is added.
 * 在 out[cap] 中构造一条消息（含结尾的 ';'）。
 * 返回其长度；放不下时返回 0。不追加 NUL。 */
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
/* 把（可能分段到达的）字符收集成消息。 */
struct remote_decoder {
    char     line[REMOTE_MAX_LINE];
    uint16_t n;
    uint8_t  overflow;          /* current line too long: drop it at '\n'           / 当前行过长：在 '\n' 处丢弃 */
    char     type;              /* result of the last complete message              / 最近一条完整消息的结果 */
    uint8_t  payload[REMOTE_MAX_PAYLOAD];
    uint16_t len;
    uint32_t errors;            /* bad hex, bad checksum, too long                  / 十六进制错误、校验和错误、过长 */
};

static inline void remote_decoder_init(struct remote_decoder *d)
{
    d->n = 0; d->overflow = 0; d->type = 0; d->len = 0; d->errors = 0;
}

/* Feed one character. Returns 1 when d->type / d->payload / d->len hold a
 * complete, checked message. '\r' and spaces are ignored; ';' or '\n'
 * ends a message.
 * 输入一个字符。当 d->type / d->payload / d->len 中是一条完整且已校验的消息时
 * 返回 1。'\r' 和空格被忽略；';' 或 '\n' 结束一条消息。 */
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
    if (n == 0) return 0;                                   /* empty line / 空行 */
    if (bad) { d->errors++; return 0; }
    uint8_t sum = (uint8_t)d->line[0];
    uint16_t len = (uint16_t)((n - 3u) / 2u);
    for (uint16_t i = 0; i <= len; i++) {                   /* payload + checksum byte / 载荷 + 校验和字节 */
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
