/* files.c -- see files.h */
/*
 * SD card mount + one-folder file list, used by the Files screen (ui.c),
 * the playlist logic in app.c (next/prev/shuffle/first file), resume at
 * boot and the console 'ls' command. Main loop only.
 *
 * Model: exactly one folder is "open" at a time (s_dir). Its entries
 * (sub-folders and audio files only, hidden/system/dot entries skipped) are
 * copied into s_ent[] and sorted: folders first, then A..Z ignoring case.
 * Paths are always built from the 8.3 short name (sfn), which is short and
 * pure ASCII; the long name is only for display.
 *
 * Path format: s_dir is "" for the root and "/DIR/SUB" otherwise, so
 * "%s/%s" always gives "/NAME" or "/DIR/SUB/NAME".
 *
 * Limits: FILES_MAX (64) entries per folder, the rest is silently ignored;
 * 128-char paths. Listing a folder reads the SD card synchronously
 * (f_readdir per entry), which takes a noticeable time on big folders.
 *
 * HINT: to support a new file type in the list, extend
 *       source_is_audio_name() in audio/source.c; this file follows it.
 * HINT: if a folder with more than 64 files seems to be "missing" files,
 *       raise FILES_MAX (files.h), at ~43 bytes of SRAM per entry.
 */
#include "files.h"
#include "ff.h"
#include "source.h"
#include "systime.h"
#include "debug.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static FATFS        s_fs;                    /* FatFs volume work area (one drive "") */
static int          s_mounted;
static char         s_dir[128] = "";         /* open folder, "" = root (see top) */
static file_entry_t s_ent[FILES_MAX];        /* sorted listing of s_dir */
static uint32_t     s_n;                     /* valid entries in s_ent */
static uint32_t     s_rng = 12345u;          /* shuffle PRNG state */

/* Mount the card (opt = 1: mount now, so a missing card is reported here
 * rather than at the first file access). Called from app_init() and again
 * by app.c when a card is inserted. Blocking (card init, up to ~1 s).
 * Returns 0 if a FAT volume was found. */
int files_mount(void)
{
    s_mounted = f_mount(&s_fs, "", 1) == FR_OK;
    if (!s_mounted) LOGE("files", "no FAT card (insert a FAT32/exFAT-off microSD)");
    return s_mounted ? 0 : -1;
}
int files_mounted(void) { return s_mounted; }

/* Card removed (app.c): unregister the volume and drop the listing, whose
 * entries belong to the old card. Files must already be closed by the
 * caller. files_mount() brings it back for the next card. */
void files_unmount(void)
{
    f_unmount("");
    s_mounted = 0;
    s_n = 0;
    s_dir[0] = 0;
}

/* Case-insensitive strcmp (ASCII only; UTF-8 bytes compare as-is). */
static int ci_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb || !ca) return ca - cb;
    }
}

/* Sort order: 1 if a goes before b. */
static int entry_less(const file_entry_t *a, const file_entry_t *b)
{
    if (a->is_dir != b->is_dir) return a->is_dir > b->is_dir;     /* folders first */
    return ci_cmp(a->show, b->show) < 0;
}

/*
 * Make 'path' the open folder and list it. Returns 0 ok, -1 no card,
 * -2 folder cannot be opened (the previous listing is then kept).
 * The listing is rebuilt from scratch: indexes from before are invalid
 * afterwards.
 */
int files_open_dir(const char *path)
{
    DIR d;
    FILINFO fi;
    if (!s_mounted) return -1;
    if (!path || !*path) path = "/";
    if (f_opendir(&d, path) != FR_OK) return -2;
    /* root is stored as "" so paths do not start with "//"; s_dir's last
     * byte is never written, so the string stays terminated */
    strncpy(s_dir, strcmp(path, "/") ? path : "", sizeof s_dir - 1u);
    s_n = 0;
    /* f_readdir returns an empty fname at the end of the folder */
    while (s_n < FILES_MAX && f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_HID | AM_SYS)) continue;
        if (fi.fname[0] == '.') continue;
        int dir = (fi.fattrib & AM_DIR) != 0;
        if (!dir && !source_is_audio_name(fi.fname)) continue;
        file_entry_t *e = &s_ent[s_n++];
        strncpy(e->show, fi.fname, FILES_SHOWN);            /* long name, may cut a UTF-8 char */
        e->show[FILES_SHOWN] = 0;
        /* altname = FatFs short 8.3 name; empty when the long name already
         * is a valid 8.3 name, then fname itself fits */
        strncpy(e->sfn, fi.altname[0] ? fi.altname : fi.fname, sizeof e->sfn - 1u);
        e->sfn[sizeof e->sfn - 1u] = 0;
        e->is_dir = (uint8_t)dir;
    }
    f_closedir(&d);
    for (uint32_t i = 1; i < s_n; i++)                      /* insertion sort, n <= 64 */
        for (uint32_t j = i; j > 0 && entry_less(&s_ent[j], &s_ent[j - 1u]); j--) {
            file_entry_t t = s_ent[j]; s_ent[j] = s_ent[j - 1u]; s_ent[j - 1u] = t;
        }
    return 0;
}

const char *files_dir(void) { return s_dir[0] ? s_dir : "/"; }
uint32_t files_count(void) { return s_n; }
const file_entry_t *files_get(uint32_t i) { return i < s_n ? &s_ent[i] : 0; }

/* Full path of entry i. Returns -1 bad index, 1 folder, 0 audio file.
 * Note: callers that test "!= 0" / nonzero treat a folder as an error. */
int files_path(uint32_t i, char *buf, uint32_t cap)
{
    if (i >= s_n) return -1;
    snprintf(buf, cap, "%s/%s", s_dir, s_ent[i].sfn);
    return s_ent[i].is_dir ? 1 : 0;
}

/* Open sub-folder i (returns -1 if i is not a folder). */
int files_enter(uint32_t i)
{
    char p[128];
    if (i >= s_n || !s_ent[i].is_dir) return -1;
    files_path(i, p, sizeof p);
    return files_open_dir(p);
}

/* Go to the parent folder: cut s_dir at its last '/'
 * ("/A/B" -> "/A", "/A" -> "" -> root). */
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
 * matches. Used to find "the current file" for next/prev. */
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
 * even in a folder without audio files. Returns -1 if none. */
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
 * one). Count the audio files, pick the k-th one. */
int files_random_audio(void)
{
    uint32_t audio = 0;
    for (uint32_t i = 0; i < s_n; i++) audio += !s_ent[i].is_dir;
    if (!audio) return -1;
    /* LCG (Numerical Recipes constants) with millis() mixed in as entropy,
     * so the order differs per boot; the low bits of an LCG are weak, so
     * use the upper bits */
    s_rng = s_rng * 1664525u + 1013904223u + millis();
    uint32_t pick = (s_rng >> 8) % audio;
    for (uint32_t i = 0; i < s_n; i++)
        if (!s_ent[i].is_dir && pick-- == 0) return (int)i;
    return -1;
}
