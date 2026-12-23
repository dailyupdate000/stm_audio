/* settings.c -- see settings.h / 参见 settings.h */
/*
 * User settings: one global struct g_set (RAM), a table k_keys[] that
 * describes every persisted field, and a text file /AUDIOBUDDY/config.ini.
 * 用户设置：一个全局结构体 g_set（位于 RAM），一张描述每个持久化字段的表
 * k_keys[]，以及一个文本文件 /AUDIOBUDDY/config.ini。
 *
 * The table drives everything: loading, saving, the console "set" and
 * "config" commands. Each entry stores the field's byte offset and size in
 * settings_t (offsetof/sizeof via the K() macro), its type, its allowed
 * range and a help line that is written into config.ini as a # comment.
 * 这张表驱动一切：加载、保存、控制台的 "set" 和 "config" 命令。每个表项
 * 保存该字段在 settings_t 中的字节偏移和大小（通过 K() 宏使用
 * offsetof/sizeof）、类型、允许范围，以及一行帮助文字；帮助文字会以 #
 * 注释的形式写入 config.ini。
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
 * 保存是延迟进行的：修改 g_set 的代码调用 settings_changed()，而
 * settings_autosave()（在 app_loop 中每 500 ms 调用一次）在 5 s 内没有任何
 * 变化后才写文件。这样可以避免每拧一下旋钮就写一次 SD 卡。
 * 在播放音频或录制备忘录时，app_loop() 不会调用 settings_autosave()：写
 * config.ini 会阻塞主循环足够长的时间，有造成音频欠载（underrun）的风险。
 * 播放停止时（无论何种原因），app_loop() 会记下播放位置，约 5 s 后写入
 * 文件。app_power_off() 直接调用 settings_save()。因此，若在播放过程中复位
 * 或电池耗尽，自播放开始以来的修改会丢失（续播会回退到上次暂停时保存的
 * 位置）。
 *
 * Context: main loop only. settings_save()/settings_load() do blocking SD I/O.
 * 调用上下文：仅限主循环。settings_save()/settings_load() 执行阻塞式 SD 读写。
 *
 * HINT: to add a setting:
 *         1. add the field to settings_t (settings.h),
 *         2. set its default in settings_defaults(),
 *         3. add a K(name, type, min, max, "help") line to k_keys[],
 *         4. optionally add it to the Settings screen (k_set[] in ui.c).
 *       Old config.ini files without the new key just keep the default.
 * 提示：添加一项设置的步骤：
 *         1. 在 settings_t（settings.h）中添加字段，
 *         2. 在 settings_defaults() 中设置其默认值，
 *         3. 在 k_keys[] 中添加一行 K(name, type, min, max, "help")，
 *         4. 可选：把它加入设置界面（ui.c 中的 k_set[]）。
 *       没有这个新键的旧 config.ini 文件会直接使用默认值。
 * HINT: never rename a key casually: existing config.ini files use the old
 *       name, which is then ignored and the user's value is lost.
 * 提示：不要随意重命名键：已有的 config.ini 文件使用旧名称，改名后旧键会被
 *       忽略，用户设置的值就丢失了。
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
static uint32_t s_dirty_at;             /* millis() of the last settings_changed() / 最近一次 settings_changed() 时的 millis() */
static int      s_dirty;                /* 1 = g_set differs from the file / 1 = g_set 与文件内容不同 */

/* Field type, decides how put_value/get_value access the bytes. T_STR is
 * a fixed char array (size includes the terminating 0).
 * 字段类型，决定 put_value/get_value 如何访问这些字节。T_STR 是定长 char
 * 数组（大小包含结尾的 0）。 */
typedef enum { T_U8, T_U16, T_U32, T_STR } ktype_t;
typedef struct { const char *name; ktype_t type; uint16_t off, size; int32_t min, max; const char *help; } cfg_key_t;

/* K(field, type, min, max, help): #n turns the field name into the key
 * string, so the config.ini key is exactly the C field name. The type must
 * match the field's C type (T_U16 for uint16_t, ...): nothing checks this
 * at compile time, and a mismatch writes the wrong number of bytes.
 * min/max are ignored for T_STR.
 * K(field, type, min, max, help)：#n 把字段名变成键字符串，因此 config.ini
 * 中的键与 C 字段名完全相同。type 必须与字段的 C 类型一致（uint16_t 对应
 * T_U16，等等）：编译时不会检查这一点，类型不匹配会写入错误的字节数。
 * 对 T_STR，min/max 被忽略。 */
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
 * Fields not listed here (last_file, last_pos_ms, ...) are zeroed.
 * 出厂默认值。在启动时、任何其他代码读取 g_set 之前调用；也在
 * settings_load() 开头调用，使文件中缺失的键获得默认值。
 * 这里未列出的字段（last_file、last_pos_ms 等）被清零。 */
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

/* WM8960 mic boost steps (LMICBOOST/RMICBOOST): 0, +13, +20, +29 dB.
 * WM8960 麦克风增益（mic boost）档位（LMICBOOST/RMICBOOST）：0、+13、+20、+29 dB。 */
static const uint8_t k_mic_gain_steps[] = { 0u, 13u, 20u, 29u };

/* Round db down to a boost step (as wm8960_set_mic_gain() does), then move
 * 'dir' steps (-1, 0, +1, ...), clamped. Used for config.ini / console and
 * by the Settings knob, which otherwise could pick 14..19 dB that the codec
 * silently treats as 13 dB.
 * 把 db 向下取整到一个增益档位（与 wm8960_set_mic_gain() 的做法相同），然后
 * 移动 'dir' 档（-1、0、+1……），并限制在范围内。用于 config.ini、控制台和
 * 设置界面的旋钮；否则旋钮可能选到 14..19 dB，而编解码器会悄悄按 13 dB
 * 处理。 */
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
 * 把文本 v 解析到 k 所描述的字段中。数字按十进制解析，并限制在
 * [min, max] 内（无效文本解析为 0，再做限幅）。字符串超长时截断。16/32 位
 * 字段使用 memcpy，因为偏移量是按字节指针计算的（避免对齐/别名问题）。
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
    /* 编解码器只有 4 个麦克风增益档位：保存实际使用的那一档 */
    if (k->off == offsetof(settings_t, mic_gain_db)) x = settings_mic_gain_step((int)x, 0);
    if (k->type == T_U8)       *p = (uint8_t)x;
    else if (k->type == T_U16) { uint16_t y = (uint16_t)x; memcpy(p, &y, 2); }
    else                       { uint32_t y = (uint32_t)x; memcpy(p, &y, 4); }
}

/* Read a numeric field as long (not for T_STR).
 * 以 long 读取一个数值字段（不适用于 T_STR）。 */
static long get_value(const cfg_key_t *k)
{
    const uint8_t *p = (const uint8_t *)&g_set + k->off;
    if (k->type == T_U8) return *p;
    if (k->type == T_U16) { uint16_t y; memcpy(&y, p, 2); return y; }
    uint32_t y; memcpy(&y, p, 4); return (long)y;
}

/* Strip leading blanks and trailing blanks/CR/LF in place (writes 0s);
 * returns the new start. Handles Windows line endings in config.ini.
 * 原地去掉开头的空白以及结尾的空白/CR/LF（写入 0）；返回新的起始位置。
 * 可处理 config.ini 中的 Windows 换行符。 */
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
 * take effect after a reboot.
 * 控制台命令 "set key value"。返回 0 表示成功，-1 表示未知键。值存入 g_set，
 * 稍后保存。大多数值在使用处读取；按键时间参数在 2 ms 内被 app.c 采用，
 * 闹钟时间由 vt_update() 采用；少数在初始化时复制的值（例如蓝牙名称）要
 * 重启后才生效。 */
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
 * 加载 config.ini（在存储卡挂载后由 app_init() 调用一次）。
 * 格式：每行 "key = value"；空行、'#' 或 ';' 注释以及 "[section]" 节标题被
 * 跳过；未知键被忽略。超过 191 个字符的行会被 f_gets 截断（剩余部分按一行
 * 无效内容解析）。若文件不存在，则用默认值创建它。
 * 返回 0 表示成功，-1 表示无法创建文件。
 */
int settings_load(void)
{
    FIL f;
    char line[192];
    settings_defaults();
    f_mkdir(AB_DIR);                        /* FR_EXIST if present: result ignored / 已存在时返回 FR_EXIST：忽略结果 */
    if (f_open(&f, AB_CONFIG, FA_READ) != FR_OK) {
        LOGI("settings", "no %s, writing defaults", AB_CONFIG);
        return settings_save();
    }
    while (f_gets(line, sizeof line, &f)) {
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';' || *s == '[') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;                            /* split into key / value / 拆分为键和值 */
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
 * 完整重写 config.ini（FA_CREATE_ALWAYS 会截断文件），每个键前面写上它的
 * 帮助文字。用户在电脑上添加的注释会在下次保存时丢失。这是一次几 KB 的
 * 阻塞式 SD 写入。
 * HINT: if power is lost during the write the file can be cut short; the
 *       missing keys then simply fall back to their defaults at next boot.
 * 提示：如果写入过程中断电，文件可能被截短；缺失的键在下次启动时会直接
 *       回退到默认值。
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

/* Mark g_set as modified; restarts the 5 s quiet timer on every call.
 * 把 g_set 标记为已修改；每次调用都会重新开始 5 s 静默计时。 */
void settings_changed(void) { s_dirty = 1; s_dirty_at = millis(); }

/* Save once the settings have been quiet for 5 s. The caller (app_loop)
 * decides WHEN saving is allowed: never while audio plays (see the top).
 * 设置在 5 s 内无变化后保存。由调用者（app_loop）决定何时允许保存：播放
 * 音频时绝不保存（见文件开头）。 */
void settings_autosave(void)
{
    if (s_dirty && (uint32_t)(millis() - s_dirty_at) > 5000u) settings_save();
}

/* Console "config": all keys as "key = value\r\n" into out (no help text).
 * Stops when less than 64 bytes are left; a longer line (last_file) can
 * still be cut by snprintf. Returns n, which overstates the length if the
 * last line was cut (snprintf returns the untruncated length); the console
 * uses strlen() on the buffer, so this does not matter there.
 * 控制台命令 "config"：把所有键以 "key = value\r\n" 的形式写入 out（不含
 * 帮助文字）。剩余空间少于 64 字节时停止；更长的行（last_file）仍可能被
 * snprintf 截断。返回 n；如果最后一行被截断，n 会大于实际长度（snprintf
 * 返回的是未截断的长度）；控制台对缓冲区使用 strlen()，所以这在那里无影响。 */
int settings_print_line(unsigned i, char *out, uint32_t cap)
{
    if (i >= sizeof k_keys / sizeof k_keys[0] || cap == 0) return -1;
    const cfg_key_t *k = &k_keys[i];
    int n = (k->type == T_STR)
          ? snprintf(out, cap, "%s = %s\r\n", k->name, (const char *)&g_set + k->off)
          : snprintf(out, cap, "%s = %ld\r\n", k->name, get_value(k));
    if (n < 0) { out[0] = 0; return 0; }
    return (n < (int)cap) ? n : (int)cap - 1;     /* cut lines: the stored length / 被截断的行：返回实际存入的长度 */
}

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
