/*
 * bt_module.h -- driver for the Bluetooth module: Feasycom FSC-BT1036C
 * (Bluetooth 5.2 Classic + BLE, NO Wi-Fi). Full explanation, command list
 * and bring-up checks: docs/bt_module.md. Datasheets: docs/datasheets/.
 * bt_module.h —— 蓝牙模块驱动：Feasycom FSC-BT1036C（蓝牙 5.2 经典蓝牙 + BLE，
 * 没有 Wi-Fi）。完整说明、命令列表和上电调试检查见 docs/bt_module.md。
 * 数据手册（datasheet）见 docs/datasheets/。
 *
 * What the module does for us
 *   - A2DP source : streams our music to a Bluetooth headset (SBC)
 *   - HFP AG      : "voice" link to the headset, which also carries the
 *                   headset microphone (needed for practice over Bluetooth)
 *   - AVRCP target: the headset's play/pause key
 *   - BLE GATT    : transparent service FFF0 for the phone / watch remote
 *                   (shared/remote_protocol.h)
 * It runs Feasycom's own firmware; we only send it AT commands. There is no
 * second firmware to build.
 * 模块为我们提供的功能：
 *   - A2DP source：把我们的音乐以流方式发送到蓝牙耳机（SBC）
 *   - HFP AG     ：到耳机的"语音"链路，同时传送耳机麦克风的声音（通过蓝牙练习时需要）
 *   - AVRCP target：耳机的播放/暂停键
 *   - BLE GATT   ：透明传输服务 FFF0，供手机 / 手表遥控使用（shared/remote_protocol.h）
 * 模块运行 Feasycom 自己的固件；我们只向它发送 AT 命令。不需要编译第二套固件。
 *
 * Wiring (hardware/README.md, board.h)
 *   USART2  PA2 TX -> module UART_RX (pin 14), PA3 RX <- UART_TX (pin 13),
 *           PA0 CTS <- UART_RTS (pin 16), PA1 RTS -> UART_CTS (pin 15),
 *           115200 8N1 with hardware flow control (datasheet: recommended)
 *   I2S3    STM32 master, module slave, 48 kHz, 16 bit, Philips:
 *           CK PC10 -> I2S_CLK (4), WS PA15 -> I2S_WS (7),
 *           SD PC12 -> I2S_IN (5) (audio to the headset),
 *           I2S3ext SD PC11 <- I2S_OUT (6) (headset microphone)
 *   RESET   PIN_BT_RESET -> RESET (8), low for >= 15 ms resets the module
 * 接线（hardware/README.md、board.h）：
 *   USART2：引脚连接见上表，115200 8N1，带硬件流控（数据手册推荐）。
 *   I2S3  ：STM32 为主机，模块为从机，48 kHz，16 bit，Philips 格式；
 *           SD PC12 -> I2S_IN (5) 传送送往耳机的音频，
 *           I2S3ext SD PC11 <- I2S_OUT (6) 传送耳机麦克风的声音。
 *   RESET ：PIN_BT_RESET -> RESET (8)，拉低 >= 15 ms 即复位模块。
 *
 * Use
 *   bt_init(name);                 // reset + configure, non-blocking
 *   bt_poll(on_event);             // main loop: runs the driver, calls on_event
 *   bt_connect_last(); bt_set_mode(LINK_MODE_HFP); ...
 *   bt_remote_send(MSG_STATUS, &status, sizeof status);   // to the phone app
 * 用法：bt_init(name) 复位并配置模块，非阻塞；bt_poll(on_event) 在主循环中调用，
 * 运行驱动并调用 on_event；bt_remote_send(...) 发送给手机 App。
 *
 * All calls are non-blocking: commands go into a queue and are sent one at a
 * time; each waits for the module's "OK" or "ERRnnn" (or 2 s timeout).
 * 所有调用都是非阻塞的：命令进入队列，一次发送一条；每条命令都等待模块返回
 * "OK" 或 "ERRnnn"（或 2 s 超时）。
 */
#ifndef BT_MODULE_H
#define BT_MODULE_H

#include <stdint.h>
#include <stddef.h>
#include "remote_protocol.h"

/* I2S rate the module is configured for (AT+I2SCFG=3, AT+HFPSR=48000).
 * Music AND voice use it, so the clock never changes.
 * 模块配置的 I2S 采样率（AT+I2SCFG=3，AT+HFPSR=48000）。
 * 音乐和语音都使用它，因此时钟从不改变。 */
#define BT_I2S_RATE         48000u
#define BT_UART_BAUD        115200u
#define BT_PROFILE          339u    /* SPP 1 + GATT server 2 + HFP AG 16 +
                                       A2DP source 64 + AVRCP target 256
                                       / SPP 1 + GATT 服务器 2 + HFP AG 16 +
                                       A2DP source 64 + AVRCP target 256（各协议位值之和） */

/* ---------- Audio mode ---------------------------------------------------- */
/* 音频模式 */
enum link_mode {
    LINK_MODE_OFF   = 0,        /* no audio route (AT+AUDROUTE=0) / 无音频路由 */
    LINK_MODE_A2DP  = 1,        /* music quality, headset mic NOT available (=1) / 音乐音质，耳机麦克风不可用 */
    LINK_MODE_HFP   = 2,        /* voice quality, headset mic available (=2) / 语音音质，耳机麦克风可用 */
};

/* ---------- Connection state (what the UI shows) ------------------------- */
/* 连接状态（界面上显示的内容） */
enum link_bt_conn {
    BT_IDLE         = 0,
    BT_SCANNING     = 1,
    BT_CONNECTING   = 2,
    BT_CONNECTED    = 3,        /* A2DP and/or HFP connected, no audio route / A2DP 和/或 HFP 已连接，无音频路由 */
    BT_STREAMING    = 4,        /* A2DP streaming (+A2DPSTAT=5) / A2DP 正在传输音频流 */
    BT_SCO_OPEN     = 5,        /* voice link open (+HFPAUDIO=1), mic flowing / 语音链路已打开，麦克风数据在传输 */
};

/* Headset key codes (values = AVRCP op_ids, as before). */
/* 耳机按键码（数值 = AVRCP op_id，与以前相同）。 */
enum avrc_key {
    AVRC_KEY_VOL_UP     = 0x41,
    AVRC_KEY_VOL_DOWN   = 0x42,
    AVRC_KEY_PLAY       = 0x44,
    AVRC_KEY_STOP       = 0x45,
    AVRC_KEY_PAUSE      = 0x46,
    AVRC_KEY_REWIND     = 0x48,
    AVRC_KEY_FAST_FWD   = 0x49,
    AVRC_KEY_FORWARD    = 0x4B, /* "next" / "下一首" */
    AVRC_KEY_BACKWARD   = 0x4C, /* "previous" / "上一首" */
};
enum hfp_key {
    HFP_KEY_ANSWER      = 1,
    HFP_KEY_HANGUP      = 2,    /* headset button while the voice link is open / 语音链路打开时按下耳机按键 */
    HFP_KEY_VOICE_REC   = 3,
    HFP_KEY_REDIAL      = 4,
};

#define BT_NAME_MAX 24
struct link_bt_state {
    uint8_t conn;               /* enum link_bt_conn                                */
    uint8_t mode;               /* enum link_mode (what is active now) / enum link_mode（当前生效的模式） */
    uint8_t bda[6];             /* peer address, zero if none / 对端地址，没有则为零 */
    uint8_t codec;              /* not reported by the module: always 0 / 模块不报告：始终为 0 */
    int8_t  rssi;               /* dBm from the last scan, 0 if unknown / 上次扫描得到的 dBm，未知时为 0 */
    char    name[BT_NAME_MAX];  /* peer name, NUL terminated / 对端名称，以 NUL 结尾 */
};

/* ---------- Events to the application ------------------------------------ */
/* 发给应用层的事件 */
enum bt_event {
    BT_EVT_READY       = 1,     /* module configured. payload: char[] version text / 模块已配置。负载：char[] 版本文本 */
    BT_EVT_STATE       = 2,     /* struct link_bt_state                             */
    BT_EVT_AVRC_KEY    = 3,     /* u8 avrc_key, u8 pressed(1)/released(0) / u8 avrc_key，u8 按下(1)/松开(0) */
    BT_EVT_HFP_KEY     = 4,     /* u8 hfp_key                                       */
    BT_EVT_REMOTE_CMD  = 5,     /* struct link_remote_cmd from the phone / watch / 来自手机 / 手表的 struct link_remote_cmd */
    BT_EVT_BLE_STATE   = 6,     /* u8 connected 0/1 / u8 是否已连接 0/1 */
    BT_EVT_HELLO       = 7,     /* phone app asked for version + status (no payload) / 手机 App 请求版本和状态（无负载） */
    BT_EVT_SCAN_DONE   = 8,     /* u8 found 0/1 (a headset to connect to) / u8 是否找到 0/1（可连接的耳机） */
};
typedef void (*bt_event_fn)(uint8_t type, const uint8_t *payload, uint8_t len);

void        bt_init(const char *name);
void        bt_poll(bt_event_fn handler);
int         bt_ready(void);                     /* configured and answering / 已配置且有应答 */

void        bt_pair(void);                      /* scan, connect to the best headset found / 扫描并连接找到的最佳耳机 */
void        bt_connect_last(void);
void        bt_disconnect(void);
void        bt_forget_all(void);
void        bt_set_mode(uint8_t link_mode);
void        bt_resume_stream(void);             /* playback (re)started: make sure A2DP streams / 播放（重新）开始：确保 A2DP 在传输音频流 */
void        bt_set_name(const char *name);

/* Phone / watch remote (BLE). Dropped if no app is connected. 0 ok, -1 dropped. */
/* 手机 / 手表遥控（BLE）。没有 App 连接时丢弃。返回 0 成功，-1 已丢弃。 */
int         bt_remote_send(char msg_type, const void *payload, size_t len);
int         bt_ble_connected(void);

/* Diagnostics */
/* 诊断 */
const char *bt_version(void);                   /* "+VER=" text, "" before the module answered / "+VER=" 文本，模块应答前为 "" */
uint32_t    bt_ms_since_rx(void);
uint32_t    bt_errors(void);                    /* ERR answers + timeouts / ERR 应答次数 + 超时次数 */
uint32_t    bt_remote_errors(void);             /* bad lines from the phone / 来自手机的错误行数 */
void        bt_raw(const char *at_command);     /* console "bt at ...": send any command / 控制台 "bt at ..."：发送任意命令 */
void        bt_log_lines(int on);               /* console "bt log": print every module line / 控制台 "bt log"：打印模块输出的每一行 */
void        bt_bridge(void);                    /* never returns: debug UART <-> module UART,
                                                   for Feasycom's PC tools (firmware update)
                                                   / 永不返回：调试 UART <-> 模块 UART 透传，
                                                   供 Feasycom 的 PC 工具使用（固件升级） */

/* For the host unit tests: feed module output without a UART. */
/* 供主机端单元测试使用：不经 UART 直接输入模块输出。 */
void        bt_test_feed(const char *text, bt_event_fn handler);
const char *bt_test_last_tx(void);              /* last command written to the module / 最后写给模块的命令 */
#if defined(HOST_BUILD)
void        bt_test_advance(uint32_t ms);       /* move the fake clock / 推进模拟时钟 */
#endif

#endif
