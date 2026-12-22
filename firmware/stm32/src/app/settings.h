/*
 * settings.h -- user settings, stored as plain text in /AUDIOBUDDY/config.ini
 * on the SD card ("key = value" lines, # comments). The file can be edited
 * on a PC; unknown keys are ignored and missing keys keep their defaults.
 * Changes are saved automatically 5 s after the last modification.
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
    /* playback */
    uint16_t speed_x100;        /* 50..200 */
    uint8_t  speed_step;        /* 5 = 0.05x per encoder click */
    uint8_t  volume;            /* 0..100 */
    uint8_t  repeat_mode;
    uint8_t  resume;            /* remember file + position */
    uint16_t skip_s;            /* fast-forward / rewind step */
    /* buttons */
    uint16_t double_click_ms;
    uint16_t long_press_ms;
    /* vibration */
    uint8_t  vib_enabled;
    uint8_t  vib_strength;      /* 30..100 */
    uint8_t  vib_mode;          /* vibtimer.h vt_mode_t, restored at boot */
    uint16_t vib_minutes;
    uint8_t  alarm_hour, alarm_min;
    /* practice */
    uint16_t sensitivity_x100;  /* 50 lenient .. 200 strict */
    uint16_t end_silence_ms;    /* attempt ends after this much quiet */
    uint8_t  practice_auto_next;/* go to next phrase when score >= pass_score */
    uint8_t  pass_score;
    uint8_t  keep_attempts;     /* keep every attempt WAV (else overwrite one) */
    uint8_t  mic_source;        /* MIC_AUTO / HEADSET / ONBOARD (wired) */
    uint8_t  mic_gain_db;
    uint8_t  beep;              /* "your turn" beep */
    uint8_t  pitch_feedback;    /* compare the melody too (intonation.c) */
    /* listening helpers (v1.1) */
    uint8_t  gap_mode;          /* pause after every phrase so you can repeat it */
    uint16_t gap_percent;       /* pause length = phrase length x gap_percent/100 + 0.5 s */
    uint8_t  subtitles;         /* show .srt/.vtt/.lrc text next to the audio file */
    /* bluetooth */
    uint8_t  bt_auto_connect;
    char     bt_name[24];
    /* system */
    uint8_t  auto_off_min;      /* 0 = never */
    uint8_t  usb_drive;         /* 1 = a computer can open the SD card as a USB drive */
    uint8_t  usb_keys;          /* 1 = a USB keyboard / mouse on an OTG adapter controls the player */
    uint8_t  contrast;
    /* state, written by the firmware */
    char     last_file[128];
    uint32_t last_pos_ms;
} settings_t;

extern settings_t g_set;

void settings_defaults(void);
int  settings_load(void);           /* 0 ok, file missing -> defaults + save */
int  settings_save(void);
void settings_changed(void);        /* schedule an automatic save */
void settings_autosave(void);       /* call from the main loop, never while audio plays */
/* mic_gain_db: round db down to a codec boost step (0/13/20/29), then move
 * dir steps (dir 0 = just round). */
uint8_t settings_mic_gain_step(int db, int dir);
/* Console: "set key value" / "get key" */
int  settings_set_by_name(const char *key, const char *value);
int  settings_print(char *out, uint32_t cap);

#endif
