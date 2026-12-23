/*
 * settings.h -- user settings, stored as plain text in /AUDIOBUDDY/config.ini
 * on the SD card ("key = value" lines, # comments). The file can be edited
 * on a PC; unknown keys are ignored and missing keys keep their defaults.
 * Changes are saved automatically 5 s after the last modification.
 * settings.h —— 用户设置，以纯文本形式保存在 SD 卡的 /AUDIOBUDDY/config.ini 中
 * （每行 "key = value"，# 开头为注释）。该文件可以在 PC 上编辑；未知的键会被
 * 忽略，缺失的键保留默认值。最后一次修改 5 s 后自动保存更改。
 */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>

#define AB_DIR          "/AUDIOBUDDY"
#define AB_CONFIG       AB_DIR "/config.ini"
#define AB_STATS        AB_DIR "/stats.csv"
#define AB_BOOKMARKS    AB_DIR "/bookmarks.csv"
#define AB_PRACTICE_DIR AB_DIR "/PRACTICE"
#define AB_REC_DIR      "/RECORD"

enum { REPEAT_OFF = 0, REPEAT_ONE, REPEAT_ALL, REPEAT_SHUFFLE, REPEAT_COUNT };
enum { MIC_AUTO = 0, MIC_HEADSET, MIC_ONBOARD };

typedef struct {
    /* playback / 播放 */
    uint16_t speed_x100;        /* 50..200 */
    uint8_t  speed_step;        /* 5 = 0.05x per encoder click / 5 = 编码器每格 0.05x */
    uint8_t  volume;            /* 0..100 */
    uint8_t  repeat_mode;
    uint8_t  resume;            /* remember file + position / 记住文件和播放位置 */
    uint16_t skip_s;            /* fast-forward / rewind step / 快进/快退步长 */
    /* buttons / 按键 */
    uint16_t double_click_ms;
    uint16_t long_press_ms;
    /* vibration / 振动 */
    uint8_t  vib_enabled;
    uint8_t  vib_strength;      /* 30..100 */
    uint8_t  vib_mode;          /* vibtimer.h vt_mode_t, restored at boot / vibtimer.h 的 vt_mode_t，开机时恢复 */
    uint16_t vib_minutes;
    uint8_t  alarm_hour, alarm_min;
    /* practice / 练习 */
    uint16_t sensitivity_x100;  /* 50 lenient .. 200 strict / 50 宽松 .. 200 严格 */
    uint16_t end_silence_ms;    /* attempt ends after this much quiet / 静音达到该时长后结束本次尝试 */
    uint8_t  practice_auto_next;/* go to next phrase when score >= pass_score / 分数 >= pass_score 时进入下一个短语 */
    uint8_t  pass_score;
    uint8_t  keep_attempts;     /* keep every attempt WAV (else overwrite one) / 保留每次尝试的 WAV（否则覆盖同一个） */
    uint8_t  mic_source;        /* MIC_AUTO / HEADSET / ONBOARD (wired) / MIC_AUTO / HEADSET / ONBOARD（有线） */
    uint8_t  mic_gain_db;
    uint8_t  beep;              /* "your turn" beep / “轮到你了”提示音 */
    uint8_t  pitch_feedback;    /* compare the melody too (intonation.c) / 同时比较旋律（intonation.c） */
    /* listening helpers (v1.1) / 听力辅助功能（v1.1） */
    uint8_t  gap_mode;          /* pause after every phrase so you can repeat it / 每个短语后暂停，便于跟读 */
    uint16_t gap_percent;       /* pause length = phrase length x gap_percent/100 + 0.5 s / 暂停时长 = 短语时长 x gap_percent/100 + 0.5 s */
    uint8_t  subtitles;         /* show .srt/.vtt/.lrc text next to the audio file / 显示音频文件旁的 .srt/.vtt/.lrc 字幕文本 */
    /* bluetooth / 蓝牙 */
    uint8_t  bt_auto_connect;
    char     bt_name[24];
    /* system / 系统 */
    uint8_t  auto_off_min;      /* 0 = never / 0 = 从不 */
    uint8_t  usb_drive;         /* 1 = a computer can open the SD card as a USB drive / 1 = 电脑可以把 SD 卡当作 U盘打开 */
    uint8_t  usb_keys;          /* 1 = a USB keyboard / mouse on an OTG adapter controls the player / 1 = 通过 OTG 转接头连接的 USB 键盘/鼠标可控制播放器 */
    uint8_t  contrast;
    /* state, written by the firmware / 状态，由固件写入 */
    char     last_file[128];
    uint32_t last_pos_ms;
} settings_t;

extern settings_t g_set;

void settings_defaults(void);
int  settings_load(void);           /* 0 ok, file missing -> defaults + save / 0 表示成功；文件缺失 -> 使用默认值并保存 */
int  settings_save(void);
void settings_changed(void);        /* schedule an automatic save / 安排一次自动保存 */
void settings_autosave(void);       /* call from the main loop, never while audio plays / 在主循环中调用，绝不能在音频播放时调用 */
/* mic_gain_db: round db down to a codec boost step (0/13/20/29), then move
 * dir steps (dir 0 = just round).
 * mic_gain_db：把 db 向下取整到编解码器的一个增强（boost）档位（0/13/20/29），
 * 然后移动 dir 个档位（dir 0 = 仅取整）。 */
uint8_t settings_mic_gain_step(int db, int dir);
/* Console: "set key value" / "get key"
 * 控制台："set key value" / "get key" */
int  settings_set_by_name(const char *key, const char *value);
int  settings_print(char *out, uint32_t cap);
/* One "key = value\r\n" line of the "config" listing: line i (0, 1, 2 ...)
 * into out; returns its length, or -1 after the last key. cap >= 160 holds
 * every line (last_file is the longest). Lets the console print the listing
 * from a small stack buffer instead of an 1800-byte static one.
 * "config" 列表中的一行 "key = value\r\n"：把第 i 行（0、1、2……）写入 out；
 * 返回其长度，最后一个键之后返回 -1。cap >= 160 可容纳每一行（last_file 最长）。
 * 这样控制台可以用一个小的栈上缓冲区输出列表，而不必用 1800 字节的静态缓冲区。 */
int  settings_print_line(unsigned i, char *out, uint32_t cap);

#endif
