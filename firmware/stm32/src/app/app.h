/*
 * app.h -- application state shared by the UI, input handling and practice.
 * app.h —— 界面（UI）、输入处理和练习功能共享的应用状态。
 */
#ifndef APP_H
#define APP_H

#include <stdint.h>

typedef enum {
    SCR_PLAYER = 0, SCR_MENU, SCR_FILES, SCR_PRACTICE, SCR_TIMER, SCR_BT,
    SCR_SETTINGS, SCR_STATS, SCR_BOOKMARKS, SCR_ABOUT, SCR_RECORD, SCR_REVIEW, SCR_USB, SCR_COUNT
} screen_t;

typedef enum { KNOB_SPEED = 0, KNOB_VOLUME } knob_t;

typedef struct {
    screen_t screen;
    int      sel, top;                 /* list cursor / scroll on list screens / 列表界面上的光标 / 滚动位置 */
    knob_t   knob;
    char     toast[28];
    uint32_t toast_until;
    /* connectivity */
    /* 连接状态 */
    uint8_t  bt_conn, bt_mode, bt_codec, ble_connected, bt_ok;
    char     bt_peer[24];
    /* hardware status */
    /* 硬件状态 */
    uint16_t battery_mv;
    uint8_t  battery_pct, charging, jack, sd_ok, codec_ok, oled_ok;
    /* UI helpers */
    /* 界面辅助状态 */
    uint8_t  locked;
    uint8_t  ab_stage;                 /* 0 none, 1 A set, 2 looping / 0 无，1 已设 A 点，2 正在循环 */
    uint32_t ab_a;
    uint8_t  last_score;               /* 255 = none / 255 = 无 */
    uint32_t last_input_ms;
    /* statistics */
    /* 统计 */
    uint32_t session_attempts, session_score_sum, total_attempts;
    uint32_t practice_ms_today;
} app_t;

extern app_t g_app;

void app_init(void);
void app_loop(void);                   /* one iteration of the main loop / 主循环的一次迭代 */
void app_toast(const char *fmt, ...);
/* vibrate + toast + forward to the smartwatch */
/* 振动 + 弹出提示（toast）+ 转发到智能手表 */
void app_alert(uint8_t kind, uint8_t vib_pattern, uint16_t value, const char *text);
/* every user action from every input ends here (see remote_protocol.h RC_*) */
/* 来自所有输入的每个用户操作最终都汇集到这里（见 remote_protocol.h RC_*） */
void app_remote(uint8_t cmd, int16_t arg);
void app_bt_set_mode(uint8_t link_mode);
void app_open_file(const char *path, uint32_t pos_ms, int autoplay);
void app_power_off(void);
int  app_usb_mode(void);               /* 1 while a computer uses the SD card (USB drive) / 电脑正在使用 SD 卡（U盘模式）时为 1 */

/* Subtitles of the open file (NULL if there are none or they are switched
 * off in the settings). See audio/subtitle.h.
 * 当前打开文件的字幕（没有字幕或在设置中关闭字幕时为 NULL）。见 audio/subtitle.h。 */
struct sub_s *app_subtitles(void);

/* Gap mode ("listen - pause - repeat"): see app.c gap_process(). */
/* 间隙模式（"听 - 停顿 - 跟读"）：见 app.c gap_process()。 */
int      app_gap_active(void);              /* currently pausing for the user / 当前正在为用户停顿 */
uint32_t app_gap_remaining_ms(void);
uint32_t app_gap_total_ms(void);

#endif
