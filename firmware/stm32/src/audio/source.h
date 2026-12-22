/*
 * source.h -- open any supported audio file and read int16 PCM from it.
 * Supported: .wav (PCM/float), .mp3. The type is detected from the file
 * header, the extension is only a hint.
 * source.h —— 打开任意受支持的音频文件并从中读取 int16 PCM。
 * 支持：.wav（PCM/浮点），.mp3。文件类型根据文件头检测，扩展名仅作为提示。
 */
#ifndef SOURCE_H
#define SOURCE_H

#include "platform.h"
#include "afile.h"
#include "wav.h"
#include "mp3_reader.h"

typedef enum { SRC_NONE = 0, SRC_WAV, SRC_MP3 } src_type_t;

typedef struct {
    src_type_t type;
    afile_t    file;
    union { wav_reader_t wav; mp3_reader_t mp3; } u;
    uint32_t   fs, ch, duration_ms;
} source_t;

int      source_open(source_t *s, const char *path);     /* 0 ok / 返回 0 表示成功 */
uint32_t source_read(source_t *s, int16_t *out, uint32_t max_frames);
int      source_seek_ms(source_t *s, uint32_t ms);
uint32_t source_pos_ms(const source_t *s);
void     source_close(source_t *s);
int      source_is_audio_name(const char *name);          /* by extension / 按扩展名判断 */

#endif
