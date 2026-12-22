/*
 * files.h -- folder browser and playlist (current folder, sorted A..Z,
 * folders first). Up to FILES_MAX entries per folder. Long names are shown,
 * the 8.3 short name is used to open the file, so RAM use stays small.
 * files.h -- 文件夹浏览器和播放列表（当前文件夹，按 A..Z 排序，文件夹在前）。
 * 每个文件夹最多 FILES_MAX 个条目。显示长文件名，打开文件时使用 8.3 短文件名，
 * 因此 RAM 占用很小。
 */
#ifndef FILES_H
#define FILES_H

#include <stdint.h>

#define FILES_MAX   64u
#define FILES_SHOWN 28u              /* characters of the long name kept / 长文件名保留的字符数 */

typedef struct {
    char    show[FILES_SHOWN + 1];   /* display name (UTF-8, may be cut) / 显示名称（UTF-8，可能被截断） */
    char    sfn[13];                 /* 8.3 name used to open / 用于打开文件的 8.3 文件名 */
    uint8_t is_dir;
} file_entry_t;

int                 files_mount(void);                 /* 0 ok / 0 表示成功 */
int                 files_mounted(void);
void                files_unmount(void);               /* card removed: forget volume + listing / 卡已拔出：丢弃卷和文件列表 */
int                 files_open_dir(const char *path);  /* "" or "/" = root / "" 或 "/" 表示根目录 */
const char         *files_dir(void);
uint32_t            files_count(void);
const file_entry_t *files_get(uint32_t i);
int                 files_enter(uint32_t i);           /* into folder i, or ".." / 进入文件夹 i，或 ".." */
int                 files_up(void);
/* full path of entry i into buf; returns 0 if it is an audio file */
/* 将条目 i 的完整路径写入 buf；若为音频文件则返回 0 */
int                 files_path(uint32_t i, char *buf, uint32_t cap);
/* playlist helpers on the current folder */
/* 基于当前文件夹的播放列表辅助函数 */
int                 files_index_of(const char *path);  /* -1 if not here / 不在此处则返回 -1 */
int                 files_next_audio(int from, int dir, int wrap);   /* -1 if none / 没有则返回 -1 */
int                 files_first_audio(void);
int                 files_random_audio(void);
const char         *files_basename(const char *path);

#endif
