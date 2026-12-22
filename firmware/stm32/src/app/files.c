/* files.c -- see files.h
 * files.c —— 见 files.h */
/*
 * SD card mount + one-folder file list, used by the Files screen (ui.c),
 * the playlist logic in app.c (next/prev/shuffle/first file), resume at
 * boot and the console 'ls' command. Main loop only.
 * SD 卡挂载 + 单个文件夹的文件列表，供 Files 界面（ui.c）、app.c 中的播放列表
 * 逻辑（下一首/上一首/随机/第一个文件）、开机续播以及控制台 'ls' 命令使用。
 * 只在主循环中调用。
 *
 * Model: exactly one folder is "open" at a time (s_dir). Its entries
 * (sub-folders and audio files only, hidden/system/dot entries skipped) are
 * copied into s_ent[] and sorted: folders first, then A..Z ignoring case.
 * Paths are always built from the 8.3 short name (sfn), which is short and
 * pure ASCII; the long name is only for display.
 * 模型：任一时刻恰好有一个文件夹处于"打开"状态（s_dir）。它的条目（只包括子
 * 文件夹和音频文件，跳过隐藏/系统/以点开头的条目）被复制到 s_ent[] 并排序：
 * 文件夹在前，然后按 A..Z 排列（忽略大小写）。路径总是由 8.3 短文件名（sfn）
 * 构建，它既短又是纯 ASCII；长文件名仅用于显示。
 *
 * Path format: s_dir is "" for the root and "/DIR/SUB" otherwise, so
 * "%s/%s" always gives "/NAME" or "/DIR/SUB/NAME".
 * 路径格式：根目录时 s_dir 为 ""，否则为 "/DIR/SUB"，因此 "%s/%s" 总是得到
 * "/NAME" 或 "/DIR/SUB/NAME"。
 *
 * Limits: FILES_MAX (64) entries per folder, the rest is silently ignored;
 * 128-char paths. Listing a folder reads the SD card synchronously
 * (f_readdir per entry), which takes a noticeable time on big folders.
 * 限制：每个文件夹最多 FILES_MAX（64）个条目，其余的被静默忽略；路径最长
 * 128 个字符。列出文件夹时同步读取 SD 卡（每个条目一次 f_readdir），对大文件夹
 * 会花费明显的时间。
 *
 * HINT: to support a new file type in the list, extend
 *       source_is_audio_name() in audio/source.c; this file follows it.
 * 提示：要在列表中支持一种新的文件类型，请扩展 audio/source.c 中的
 *       source_is_audio_name()；本文件会随之生效。
 * HINT: if a folder with more than 64 files seems to be "missing" files,
 *       raise FILES_MAX (files.h), at ~43 bytes of SRAM per entry.
 * 提示：如果一个超过 64 个文件的文件夹看起来"少了"文件，请增大 FILES_MAX
 *       （files.h），每个条目约占 43 字节 SRAM。
 */
#include "files.h"
#include "ff.h"
#include "source.h"
#include "systime.h"
#include "debug.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static FATFS        s_fs;                    /* FatFs volume work area (one drive "") / FatFs 卷工作区（单个驱动器 ""） */
static int          s_mounted;
static char         s_dir[128] = "";         /* open folder, "" = root (see top) / 当前打开的文件夹，"" = 根目录（见文件开头） */
static file_entry_t s_ent[FILES_MAX];        /* sorted listing of s_dir / s_dir 的已排序列表 */
static uint32_t     s_n;                     /* valid entries in s_ent / s_ent 中的有效条目数 */
static uint32_t     s_rng = 12345u;          /* shuffle PRNG state / 随机播放用的伪随机数发生器状态 */

/* Mount the card (opt = 1: mount now, so a missing card is reported here
 * rather than at the first file access). Called from app_init() and again
 * by app.c when a card is inserted. Blocking (card init, up to ~1 s).
 * Returns 0 if a FAT volume was found.
 * 挂载存储卡（opt = 1：立即挂载，这样缺卡会在这里报告，而不是等到第一次访问
 * 文件时）。由 app_init() 调用，插卡时 app.c 会再次调用。阻塞执行（卡初始化，
 * 最长约 1 s）。找到 FAT 卷时返回 0。 */
int files_mount(void)
{
    s_mounted = f_mount(&s_fs, "", 1) == FR_OK;
    if (!s_mounted) LOGE("files", "no FAT card (insert a FAT32/exFAT-off microSD)");
    return s_mounted ? 0 : -1;
}
int files_mounted(void) { return s_mounted; }

/* Card removed (app.c): unregister the volume and drop the listing, whose
 * entries belong to the old card. Files must already be closed by the
 * caller. files_mount() brings it back for the next card.
 * 存储卡被拔出（由 app.c 调用）：注销该卷并丢弃文件列表，因为列表条目属于旧卡。
 * 调用者必须事先关闭所有文件。对下一张卡，files_mount() 会重新挂载。 */
void files_unmount(void)
{
    f_unmount("");
    s_mounted = 0;
    s_n = 0;
    s_dir[0] = 0;
}

/* Case-insensitive strcmp (ASCII only; UTF-8 bytes compare as-is).
 * 忽略大小写的 strcmp（仅限 ASCII；UTF-8 字节按原样比较）。 */
static int ci_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb || !ca) return ca - cb;
    }
}

/* Sort order: 1 if a goes before b.
 * 排序规则：a 应排在 b 之前时返回 1。 */
static int entry_less(const file_entry_t *a, const file_entry_t *b)
{
    if (a->is_dir != b->is_dir) return a->is_dir > b->is_dir;     /* folders first / 文件夹在前 */
    return ci_cmp(a->show, b->show) < 0;
}

/*
 * Make 'path' the open folder and list it. Returns 0 ok, -1 no card,
 * -2 folder cannot be opened (the previous listing is then kept).
 * The listing is rebuilt from scratch: indexes from before are invalid
 * afterwards.
 * 把 'path' 设为当前打开的文件夹并列出其内容。返回 0 表示成功，-1 表示无卡，
 * -2 表示文件夹无法打开（此时保留之前的列表）。列表从头重建：之前的索引在此后
 * 全部失效。
 */
int files_open_dir(const char *path)
{
    DIR d;
    FILINFO fi;
    if (!s_mounted) return -1;
    if (!path || !*path) path = "/";
    if (f_opendir(&d, path) != FR_OK) return -2;
    /* root is stored as "" so paths do not start with "//"; s_dir's last
     * byte is never written, so the string stays terminated
     * 根目录存为 ""，使路径不会以 "//" 开头；s_dir 的最后一个字节从不被写入，
     * 因此字符串始终以 0 结尾 */
    strncpy(s_dir, strcmp(path, "/") ? path : "", sizeof s_dir - 1u);
    s_n = 0;
    /* f_readdir returns an empty fname at the end of the folder
     * 到达文件夹末尾时 f_readdir 返回空的 fname */
    while (s_n < FILES_MAX && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_HID | AM_SYS)) continue;
        if (fi.fname[0] == '.') continue;
        int dir = (fi.fattrib & AM_DIR) != 0;
        if (!dir && !source_is_audio_name(fi.fname)) continue;
        file_entry_t *e = &s_ent[s_n++];
        strncpy(e->show, fi.fname, FILES_SHOWN);            /* long name, may cut a UTF-8 char / 长文件名，可能截断一个 UTF-8 字符 */
        e->show[FILES_SHOWN] = 0;
        /* altname = FatFs short 8.3 name; empty when the long name already
         * is a valid 8.3 name, then fname itself fits
         * altname = FatFs 的 8.3 短文件名；当长文件名本身已是合法的 8.3 名称时
         * 它为空，此时直接使用 fname 即可 */
        strncpy(e->sfn, fi.altname[0] ? fi.altname : fi.fname, sizeof e->sfn - 1u);
        e->sfn[sizeof e->sfn - 1u] = 0;
        e->is_dir = (uint8_t)dir;
    }
    f_closedir(&d);
    for (uint32_t i = 1; i < s_n; i++)                      /* insertion sort, n <= 64 / 插入排序，n <= 64 */
        for (uint32_t j = i; j > 0 && entry_less(&s_ent[j], &s_ent[j - 1u]); j--) {
            file_entry_t t = s_ent[j]; s_ent[j] = s_ent[j - 1u]; s_ent[j - 1u] = t;
        }
    return 0;
}

const char *files_dir(void) { return s_dir[0] ? s_dir : "/"; }
uint32_t files_count(void) { return s_n; }
const file_entry_t *files_get(uint32_t i) { return i < s_n ? &s_ent[i] : 0; }

/* Full path of entry i. Returns -1 bad index, 1 folder, 0 audio file.
 * Note: callers that test "!= 0" / nonzero treat a folder as an error.
 * 条目 i 的完整路径。返回 -1 表示索引无效，1 表示文件夹，0 表示音频文件。
 * 注意：以 "!= 0" / 非零判断的调用者会把文件夹当作错误。 */
int files_path(uint32_t i, char *buf, uint32_t cap)
{
    if (i >= s_n) return -1;
    snprintf(buf, cap, "%s/%s", s_dir, s_ent[i].sfn);
    return s_ent[i].is_dir ? 1 : 0;
}

/* Open sub-folder i (returns -1 if i is not a folder).
 * 打开子文件夹 i（若 i 不是文件夹则返回 -1）。 */
int files_enter(uint32_t i)
{
    char p[128];
    if (i >= s_n || !s_ent[i].is_dir) return -1;
    files_path(i, p, sizeof p);
    return files_open_dir(p);
}

/* Go to the parent folder: cut s_dir at its last '/'
 * ("/A/B" -> "/A", "/A" -> "" -> root).
 * 回到上级文件夹：在 s_dir 的最后一个 '/' 处截断
 * （"/A/B" -> "/A"，"/A" -> "" -> 根目录）。 */
int files_up(void)
{
    char p[128];
    strncpy(p, s_dir, sizeof p);
    char *slash = strrchr(p, '/');
    if (!slash) return files_open_dir("/");
    *slash = 0;
    return files_open_dir(p[0] ? p : "/");
}

const char *files_basename(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

/* Index of the audio file 'path' in the open folder, or -1.
 * Only the base name is compared (short or long name, case-insensitive),
 * not the folder: a file with the same name in another folder also
 * matches. Used to find "the current file" for next/prev.
 * 音频文件 'path' 在当前打开文件夹中的索引，找不到时为 -1。只比较文件名部分
 * （短文件名或长文件名，忽略大小写），不比较文件夹：其他文件夹中的同名文件也
 * 会匹配。用于为下一首/上一首找到"当前文件"。 */
int files_index_of(const char *path)
{
    const char *base = files_basename(path);
    for (uint32_t i = 0; i < s_n; i++)
        if (!s_ent[i].is_dir && (!ci_cmp(s_ent[i].sfn, base) || !ci_cmp(s_ent[i].show, base))) return (int)i;
    return -1;
}

/* Step from index 'from' in direction dir (+1/-1), skipping folders, to the
 * next audio file. from = -1 starts before the first entry. With wrap the
 * search continues at the other end; at most s_n steps, so it terminates
 * even in a folder without audio files. Returns -1 if none.
 * 从索引 'from' 出发沿 dir（+1/-1）方向移动，跳过文件夹，找到下一个音频文件。
 * from = -1 表示从第一个条目之前开始。启用 wrap 时搜索会从另一端继续；最多走
 * s_n 步，因此即使文件夹中没有音频文件也会结束。找不到时返回 -1。 */
int files_next_audio(int from, int dir, int wrap)
{
    if (!s_n) return -1;
    int i = from;
    for (uint32_t k = 0; k < s_n; k++) {
        i += dir;
        if (i < 0 || i >= (int)s_n) {
            if (!wrap) return -1;
            i = i < 0 ? (int)s_n - 1 : 0;
        }
        if (!s_ent[i].is_dir) return i;
    }
    return -1;
}

int files_first_audio(void) { return files_next_audio(-1, +1, 0); }

/* Shuffle: a random audio file of the open folder (may repeat the current
 * one). Count the audio files, pick the k-th one.
 * 随机播放：当前打开文件夹中的一个随机音频文件（可能与当前文件重复）。先统计
 * 音频文件数量，再选出第 k 个。 */
int files_random_audio(void)
{
    uint32_t audio = 0;
    for (uint32_t i = 0; i < s_n; i++) audio += !s_ent[i].is_dir;
    if (!audio) return -1;
    /* LCG (Numerical Recipes constants) with millis() mixed in as entropy,
     * so the order differs per boot; the low bits of an LCG are weak, so
     * use the upper bits
     * 线性同余发生器（LCG，采用 Numerical Recipes 的常数），混入 millis() 作为
     * 熵，使每次开机的顺序不同；LCG 的低位随机性较差，因此取高位 */
    s_rng = s_rng * 1664525u + 1013904223u + millis();
    uint32_t pick = (s_rng >> 8) % audio;
    for (uint32_t i = 0; i < s_n; i++)
        if (!s_ent[i].is_dir && pick-- == 0) return (int)i;
    return -1;
}
