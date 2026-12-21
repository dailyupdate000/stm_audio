/*
 * files.h -- folder browser and playlist (current folder, sorted A..Z,
 * folders first). Up to FILES_MAX entries per folder. Long names are shown,
 * the 8.3 short name is used to open the file, so RAM use stays small.
 */
#ifndef FILES_H
#define FILES_H

#include <stdint.h>

#define FILES_MAX   64u
#define FILES_SHOWN 28u              /* characters of the long name kept */

typedef struct {
    char    show[FILES_SHOWN + 1];   /* display name (UTF-8, may be cut) */
    char    sfn[13];                 /* 8.3 name used to open */
    uint8_t is_dir;
} file_entry_t;

int                 files_mount(void);                 /* 0 ok */
int                 files_mounted(void);
void                files_unmount(void);               /* card removed: forget volume + listing */
int                 files_open_dir(const char *path);  /* "" or "/" = root */
const char         *files_dir(void);
uint32_t            files_count(void);
const file_entry_t *files_get(uint32_t i);
int                 files_enter(uint32_t i);           /* into folder i, or ".." */
int                 files_up(void);
/* full path of entry i into buf; returns 0 if it is an audio file */
int                 files_path(uint32_t i, char *buf, uint32_t cap);
/* playlist helpers on the current folder */
int                 files_index_of(const char *path);  /* -1 if not here */
int                 files_next_audio(int from, int dir, int wrap);   /* -1 if none */
int                 files_first_audio(void);
int                 files_random_audio(void);
const char         *files_basename(const char *path);

#endif
