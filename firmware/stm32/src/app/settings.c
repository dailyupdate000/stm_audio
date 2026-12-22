/* settings.c -- see settings.h */
/*
 * User settings: one global struct g_set (RAM), a table k_keys[] that
 * describes every persisted field, and a text file /AUDIOBUDDY/config.ini.
 *
 * The table drives everything: loading, saving, the console "set" and
 * "config" commands. Each entry stores the field's byte offset and size in
 * settings_t (offsetof/sizeof via the K() macro), its type, its allowed
 * range and a help line that is written into config.ini as a # comment.
 *
 * Saving is lazy: code that changes g_set calls settings_changed(), and
 * settings_autosave() (app_loop, every 500 ms) writes the file once nothing
 * has changed for 5 s. This avoids SD writes for every knob click.
 * app_loop() does NOT call settings_autosave() while audio plays or a memo
 * is recorded: a config.ini write blocks the loop long enough to risk an
 * audio underrun. When playback stops (for any reason) app_loop() stores
 * the position, and the file is written ~5 s later. app_power_off() calls
 * settings_save() directly. So a reset or a dead battery DURING playback
 * loses changes made since playback started (resume falls back to the
 * position saved at the last pause).
 *
 * Context: main loop only. settings_save()/settings_load() do blocking SD I/O.
 *
 * HINT: to add a setting:
 *         1. add the field to settings_t (settings.h),
 *         2. set its default in settings_defaults(),
 *         3. add a K(name, type, min, max, "help") line to k_keys[],
 *         4. optionally add it to the Settings screen (k_set[] in ui.c).
 *       Old config.ini files without the new key just keep the default.
 * HINT: never rename a key casually: existing config.ini files use the old
 *       name, which is then ignored and the user's value is lost.
 */
#include "settings.h"
#include "ff.h"
#include "systime.h"
#include "debug.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

settings_t g_set;
static uint32_t s_dirty_at;             /* millis() of the last settings_changed() */
static int      s_dirty;                /* 1 = g_set differs from the file */

/* Field type, decides how put_value/get_value access the bytes. T_STR is
 * a fixed char array (size includes the terminating 0). */
typedef enum { T_U8, T_U16, T_U32, T_STR } ktype_t;
typedef struct { const char *name; ktype_t type; uint16_t off, size; int32_t min, max; const char *help; } cfg_key_t;

/* K(field, type, min, max, help): #n turns the field name into the key
 * string, so the config.ini key is exactly the C field name. The type must
 * match the field's C type (T_U16 for uint16_t, ...): nothing checks this
 * at compile time, and a mismatch writes the wrong number of bytes.
 * min/max are ignored for T_STR. */
#define K(n, t, mn, mx, h) { #n, t, (uint16_t)offsetof(settings_t, n), (uint16_t)sizeof(((settings_t *)0)->n), mn, mx, h }
static const cfg_key_t k_keys[] = {
    K(speed_x100,        T_U16, 50, 200,  "playback speed x100 (50 = 0.5x, 200 = 2.0x), pitch stays the same"),
    K(speed_step,        T_U8,  1, 25,    "speed change per encoder click, x100"),
    K(volume,            T_U8,  0, 100,   "volume %"),
    K(repeat_mode,       T_U8,  0, 3,     "0 off, 1 repeat file, 2 repeat folder, 3 shuffle"),
    K(resume,            T_U8,  0, 1,     "1 = continue where you stopped"),
    K(skip_s,            T_U16, 1, 60,    "rewind / fast-forward step in seconds"),
    K(double_click_ms,   T_U16, 150, 800, "max gap between the clicks of a double click"),
    K(long_press_ms,     T_U16, 300, 2000,"hold time for a long press"),
    K(vib_enabled,       T_U8,  0, 1,     "vibration on/off"),
    K(vib_strength,      T_U8,  30, 100,  "vibration strength %"),
    K(vib_mode,          T_U8,  0, 4,     "timer: 0 off, 1 interval, 2 countdown, 3 pomodoro, 4 daily alarm"),
    K(vib_minutes,       T_U16, 1, 600,   "timer minutes (interval / countdown / pomodoro work time)"),
    K(alarm_hour,        T_U8,  0, 23,    "daily alarm hour"),
    K(alarm_min,         T_U8,  0, 59,    "daily alarm minute"),
    K(sensitivity_x100,  T_U16, 50, 200,  "practice strictness (50 lenient .. 200 strict)"),
    K(end_silence_ms,    T_U16, 500, 4000,"your attempt ends after this much silence"),
    K(practice_auto_next,T_U8,  0, 1,     "1 = go to the next phrase after a passing score"),
    K(pass_score,        T_U8,  0, 100,   "score needed to pass a phrase"),
    K(keep_attempts,     T_U8,  0, 1,     "1 = keep every attempt as a WAV file"),
    K(mic_source,        T_U8,  0, 2,     "wired mic: 0 auto, 1 headset, 2 on-board"),
    K(mic_gain_db,       T_U8,  0, 29,    "mic boost dB (0, 13, 20, 29)"),
    K(beep,              T_U8,  0, 1,     "beep before recording"),
    K(pitch_feedback,    T_U8,  0, 1,     "1 = also judge the melody (intonation) of your attempt"),
    K(gap_mode,          T_U8,  0, 1,     "1 = pause after every phrase so you can repeat it aloud"),
    K(gap_percent,       T_U16, 50, 300,  "pause length in % of the phrase length (+0.5 s)"),
    K(subtitles,         T_U8,  0, 1,     "1 = show the .srt/.vtt/.lrc file that has the audio's name"),
    K(bt_auto_connect,   T_U8,  0, 1,     "reconnect the last headset at power on"),
    K(bt_name,           T_STR, 0, 0,     "Bluetooth / BLE device name"),
    K(auto_off_min,      T_U8,  0, 120,   "power off after N idle minutes (0 = never)"),
    K(contrast,          T_U8,  1, 255,   "display contrast"),
    K(usb_drive,         T_U8,  0, 1,     "1 = USB cable to a computer opens the card as a USB drive (0 = charge only)"),
    K(usb_keys,          T_U8,  0, 1,     "1 = a USB keyboard / mouse on an OTG adapter controls the player"),
    K(last_file,         T_STR, 0, 0,     "(state) last file"),
    K(last_pos_ms,       T_U32, 0, 0x7FFFFFFF, "(state) last position"),
};

/* Factory values. Called at boot before anything else reads g_set, and at
 * the start of settings_load() so keys missing in the file get defaults.
 * Fields not listed here (last_file, last_pos_ms, ...) are zeroed. */
void settings_defaults(void)
{
    memset(&g_set, 0, sizeof g_set);
    g_set.speed_x100 = 100;   g_set.speed_step = 5;   g_set.volume = 60;
    g_set.repeat_mode = REPEAT_OFF; g_set.resume = 1; g_set.skip_s = 5;
    g_set.double_click_ms = 350; g_set.long_press_ms = 700;
    g_set.vib_enabled = 1;    g_set.vib_strength = 80; g_set.vib_mode = 0; g_set.vib_minutes = 25;
    g_set.alarm_hour = 7;     g_set.alarm_min = 0;
    g_set.sensitivity_x100 = 100; g_set.end_silence_ms = 1200;
    g_set.practice_auto_next = 0; g_set.pass_score = 80; g_set.keep_attempts = 0;
    g_set.mic_source = MIC_AUTO; g_set.mic_gain_db = 20; g_set.beep = 1;
    g_set.pitch_feedback = 1;
    g_set.gap_mode = 0;       g_set.gap_percent = 120; g_set.subtitles = 1;
    g_set.bt_auto_connect = 1;
    strcpy(g_set.bt_name, "AudioBuddy");
    g_set.auto_off_min = 15;  g_set.contrast = 0x8F;
    g_set.usb_drive = 1;
    g_set.usb_keys = 1;
}

/* WM8960 mic boost steps (LMICBOOST/RMICBOOST): 0, +13, +20, +29 dB. */
static const uint8_t k_mic_gain_steps[] = { 0u, 13u, 20u, 29u };

/* Round db down to a boost step (as wm8960_set_mic_gain() does), then move
 * 'dir' steps (-1, 0, +1, ...), clamped. Used for config.ini / console and
 * by the Settings knob, which otherwise could pick 14..19 dB that the codec
 * silently treats as 13 dB. */
uint8_t settings_mic_gain_step(int db, int dir)
{
    int i = (int)(sizeof k_mic_gain_steps / sizeof k_mic_gain_steps[0]) - 1;
    while (i > 0 && db < (int)k_mic_gain_steps[i]) i--;
    i += dir;
    if (i < 0) i = 0;
    if (i > 3) i = 3;
    return k_mic_gain_steps[i];
}

/*
 * Parse text v into the field described by k. Numbers are decimal and
 * clamped to [min, max] (garbage parses as 0, then clamped). Strings are
 * cut to fit. memcpy is used for 16/32-bit fields because the offset is
 * computed as a byte pointer (avoids alignment/aliasing worries).
 */
static void put_value(const cfg_key_t *k, const char *v)
{
    uint8_t *p = (uint8_t *)&g_set + k->off;
    if (k->type == T_STR) {
        strncpy((char *)p, v, k->size - 1u);
        ((char *)p)[k->size - 1u] = 0;
        return;
    }
    long x = strtol(v, 0, 10);
    if (x < k->min) x = k->min;
    if (x > k->max) x = k->max;
    /* the codec has only 4 mic boost steps: store the one actually used */
    if (k->off == offsetof(settings_t, mic_gain_db)) x = settings_mic_gain_step((int)x, 0);
    if (k->type == T_U8)       *p = (uint8_t)x;
    else if (k->type == T_U16) { uint16_t y = (uint16_t)x; memcpy(p, &y, 2); }
    else                       { uint32_t y = (uint32_t)x; memcpy(p, &y, 4); }
}

/* Read a numeric field as long (not for T_STR). */
static long get_value(const cfg_key_t *k)
{
    const uint8_t *p = (const uint8_t *)&g_set + k->off;
    if (k->type == T_U8) return *p;
    if (k->type == T_U16) { uint16_t y; memcpy(&y, p, 2); return y; }
    uint32_t y; memcpy(&y, p, 4); return (long)y;
}

/* Strip leading blanks and trailing blanks/CR/LF in place (writes 0s);
 * returns the new start. Handles Windows line endings in config.ini. */
static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

/* Console "set key value". Returns 0 ok, -1 unknown key. The value is
 * stored in g_set and saved later. Most values are read where they are
 * used; the click timings are picked up by app.c within 2 ms, the alarm
 * time by vt_update(); a few copied at init (e.g. the Bluetooth name) only
 * take effect after a reboot. */
int settings_set_by_name(const char *key, const char *value)
{
    for (unsigned i = 0; i < sizeof k_keys / sizeof k_keys[0]; i++)
        if (!strcmp(k_keys[i].name, key)) { put_value(&k_keys[i], value); settings_changed(); return 0; }
    return -1;
}

/*
 * Load config.ini (called once from app_init() after the card is mounted).
 * Format: "key = value" per line; blank lines, '#' or ';' comments and
 * "[section]" headers are skipped; unknown keys are ignored. Lines longer
 * than 191 chars are split by f_gets (the rest is parsed as a bad line).
 * If the file does not exist it is created with the defaults.
 * Returns 0 ok, -1 if the file could not be created.
 */
int settings_load(void)
{
    FIL f;
    char line[192];
    settings_defaults();
    f_mkdir(AB_DIR);                        /* FR_EXIST if present: result ignored */
    if (f_open(&f, AB_CONFIG, FA_READ) != FR_OK) {
        LOGI("settings", "no %s, writing defaults", AB_CONFIG);
        return settings_save();
    }
    while (f_gets(line, sizeof line, &f)) {
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';' || *s == '[') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;                            /* split into key / value */
        char *key = trim(s), *val = trim(eq + 1);
        for (unsigned i = 0; i < sizeof k_keys / sizeof k_keys[0]; i++)
            if (!strcmp(k_keys[i].name, key)) { put_value(&k_keys[i], val); break; }
    }
    f_close(&f);
    s_dirty = 0;
    LOGI("settings", "loaded %s", AB_CONFIG);
    return 0;
}

/*
 * Rewrite config.ini completely (FA_CREATE_ALWAYS truncates), every key
 * preceded by its help text. Any comments the user added on the PC are
 * lost on the next save. Blocking SD write of a few KB.
 * HINT: if power is lost during the write the file can be cut short; the
 *       missing keys then simply fall back to their defaults at next boot.
 */
int settings_save(void)
{
    FIL f;
    f_mkdir(AB_DIR);
    if (f_open(&f, AB_CONFIG, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { LOGE("settings", "cannot write %s", AB_CONFIG); return -1; }
    f_printf(&f, "# Audio Buddy settings. Edit on a PC if you like; see docs/user_manual.md.\n");
    for (unsigned i = 0; i < sizeof k_keys / sizeof k_keys[0]; i++) {
        const cfg_key_t *k = &k_keys[i];
        f_printf(&f, "\n# %s\n", k->help);
        if (k->type == T_STR) f_printf(&f, "%s = %s\n", k->name, (const char *)&g_set + k->off);
        else                  f_printf(&f, "%s = %ld\n", k->name, get_value(k));
    }
    f_close(&f);
    s_dirty = 0;
    return 0;
}

/* Mark g_set as modified; restarts the 5 s quiet timer on every call. */
void settings_changed(void) { s_dirty = 1; s_dirty_at = millis(); }

/* Save once the settings have been quiet for 5 s. The caller (app_loop)
 * decides WHEN saving is allowed: never while audio plays (see the top). */
void settings_autosave(void)
{
    if (s_dirty && (uint32_t)(millis() - s_dirty_at) > 5000u) settings_save();
}

/* Console "config": all keys as "key = value\r\n" into out (no help text).
 * Stops when less than 64 bytes are left; a longer line (last_file) can
 * still be cut by snprintf. Returns n, which overstates the length if the
 * last line was cut (snprintf returns the untruncated length); the console
 * uses strlen() on the buffer, so this does not matter there. */
int settings_print(char *out, uint32_t cap)
{
    uint32_t n = 0;
    for (unsigned i = 0; i < sizeof k_keys / sizeof k_keys[0] && n + 64u < cap; i++) {
        const cfg_key_t *k = &k_keys[i];
        if (k->type == T_STR) n += (uint32_t)snprintf(out + n, cap - n, "%s = %s\r\n", k->name, (const char *)&g_set + k->off);
        else                  n += (uint32_t)snprintf(out + n, cap - n, "%s = %ld\r\n", k->name, get_value(k));
    }
    return (int)n;
}
