/*
 * bt_module.h -- driver for the Bluetooth module: Feasycom FSC-BT1036C
 * (Bluetooth 5.2 Classic + BLE, NO Wi-Fi). Full explanation, command list
 * and bring-up checks: docs/bt_module.md. Datasheets: docs/datasheets/.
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
 *
 * Use
 *   bt_init(name);                 // reset + configure, non-blocking
 *   bt_poll(on_event);             // main loop: runs the driver, calls on_event
 *   bt_connect_last(); bt_set_mode(LINK_MODE_HFP); ...
 *   bt_remote_send(MSG_STATUS, &status, sizeof status);   // to the phone app
 *
 * All calls are non-blocking: commands go into a queue and are sent one at a
 * time; each waits for the module's "OK" or "ERRnnn" (or 2 s timeout).
 */
#ifndef BT_MODULE_H
#define BT_MODULE_H

#include <stdint.h>
#include <stddef.h>
#include "remote_protocol.h"

/* I2S rate the module is configured for (AT+I2SCFG=3, AT+HFPSR=48000).
 * Music AND voice use it, so the clock never changes. */
#define BT_I2S_RATE         48000u
#define BT_UART_BAUD        115200u
#define BT_PROFILE          339u    /* SPP 1 + GATT server 2 + HFP AG 16 +
                                       A2DP source 64 + AVRCP target 256 */

/* ---------- Audio mode ---------------------------------------------------- */
enum link_mode {
    LINK_MODE_OFF   = 0,        /* no audio route (AT+AUDROUTE=0)                    */
    LINK_MODE_A2DP  = 1,        /* music quality, headset mic NOT available (=1)    */
    LINK_MODE_HFP   = 2,        /* voice quality, headset mic available (=2)        */
};

/* ---------- Connection state (what the UI shows) ------------------------- */
enum link_bt_conn {
    BT_IDLE         = 0,
    BT_SCANNING     = 1,
    BT_CONNECTING   = 2,
    BT_CONNECTED    = 3,        /* A2DP and/or HFP connected, no audio route         */
    BT_STREAMING    = 4,        /* A2DP streaming (+A2DPSTAT=5)                      */
    BT_SCO_OPEN     = 5,        /* voice link open (+HFPAUDIO=1), mic flowing        */
};

/* Headset key codes (values = AVRCP op_ids, as before). */
enum avrc_key {
    AVRC_KEY_VOL_UP     = 0x41,
    AVRC_KEY_VOL_DOWN   = 0x42,
    AVRC_KEY_PLAY       = 0x44,
    AVRC_KEY_STOP       = 0x45,
    AVRC_KEY_PAUSE      = 0x46,
    AVRC_KEY_REWIND     = 0x48,
    AVRC_KEY_FAST_FWD   = 0x49,
    AVRC_KEY_FORWARD    = 0x4B, /* "next"     */
    AVRC_KEY_BACKWARD   = 0x4C, /* "previous" */
};
enum hfp_key {
    HFP_KEY_ANSWER      = 1,
    HFP_KEY_HANGUP      = 2,    /* headset button while the voice link is open       */
    HFP_KEY_VOICE_REC   = 3,
    HFP_KEY_REDIAL      = 4,
};

#define BT_NAME_MAX 24
struct link_bt_state {
    uint8_t conn;               /* enum link_bt_conn                                */
    uint8_t mode;               /* enum link_mode (what is active now)             */
    uint8_t bda[6];             /* peer address, zero if none                       */
    uint8_t codec;              /* not reported by the module: always 0             */
    int8_t  rssi;               /* dBm from the last scan, 0 if unknown             */
    char    name[BT_NAME_MAX];  /* peer name, NUL terminated                        */
};

/* ---------- Events to the application ------------------------------------ */
enum bt_event {
    BT_EVT_READY       = 1,     /* module configured. payload: char[] version text  */
    BT_EVT_STATE       = 2,     /* struct link_bt_state                             */
    BT_EVT_AVRC_KEY    = 3,     /* u8 avrc_key, u8 pressed(1)/released(0)           */
    BT_EVT_HFP_KEY     = 4,     /* u8 hfp_key                                       */
    BT_EVT_REMOTE_CMD  = 5,     /* struct link_remote_cmd from the phone / watch    */
    BT_EVT_BLE_STATE   = 6,     /* u8 connected 0/1                                 */
    BT_EVT_HELLO       = 7,     /* phone app asked for version + status (no payload) */
    BT_EVT_SCAN_DONE   = 8,     /* u8 found 0/1 (a headset to connect to)           */
};
typedef void (*bt_event_fn)(uint8_t type, const uint8_t *payload, uint8_t len);

void        bt_init(const char *name);
void        bt_poll(bt_event_fn handler);
int         bt_ready(void);                     /* configured and answering */

void        bt_pair(void);                      /* scan, connect to the best headset found */
void        bt_connect_last(void);
void        bt_disconnect(void);
void        bt_forget_all(void);
void        bt_set_mode(uint8_t link_mode);
void        bt_resume_stream(void);             /* playback (re)started: make sure A2DP streams */
void        bt_set_name(const char *name);

/* Phone / watch remote (BLE). Dropped if no app is connected. 0 ok, -1 dropped. */
int         bt_remote_send(char msg_type, const void *payload, size_t len);
int         bt_ble_connected(void);

/* Diagnostics */
const char *bt_version(void);                   /* "+VER=" text, "" before the module answered */
uint32_t    bt_ms_since_rx(void);
uint32_t    bt_errors(void);                    /* ERR answers + timeouts */
uint32_t    bt_remote_errors(void);             /* bad lines from the phone */
void        bt_raw(const char *at_command);     /* console "bt at ...": send any command */
void        bt_log_lines(int on);               /* console "bt log": print every module line */
void        bt_bridge(void);                    /* never returns: debug UART <-> module UART,
                                                   for Feasycom's PC tools (firmware update) */

/* For the host unit tests: feed module output without a UART. */
void        bt_test_feed(const char *text, bt_event_fn handler);
const char *bt_test_last_tx(void);              /* last command written to the module */
#if defined(HOST_BUILD)
void        bt_test_advance(uint32_t ms);       /* move the fake clock */
#endif

#endif
