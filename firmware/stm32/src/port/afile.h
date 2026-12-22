/*
 * afile.h -- minimal file API used by the audio decoders and the recorder.
 * Target: FatFs (port/afile_fatfs.c).  PC tests/tools: stdio (tests/host/afile_stdio.c).
 * afile.h —— 供音频解码器和录音模块使用的最小文件 API。
 * 目标板：FatFs（port/afile_fatfs.c）。PC 测试/工具：stdio（tests/host/afile_stdio.c）。
 */
#ifndef AFILE_H
#define AFILE_H

#include "platform.h"

#if defined(HOST_BUILD)
#include <stdio.h>
typedef struct { FILE *fp; uint32_t size; } afile_t;
#else
#include "ff.h"
typedef struct { FIL fil; int open; } afile_t;
#endif

enum { AFILE_READ = 0, AFILE_WRITE = 1 /* create / truncate / 创建 / 截断 */ };

int      afile_open(afile_t *f, const char *path, int mode);   /* 0 = ok / 0 = 成功 */
int32_t  afile_read(afile_t *f, void *buf, uint32_t n);        /* bytes or -1 / 字节数或 -1 */
int32_t  afile_write(afile_t *f, const void *buf, uint32_t n);
int      afile_seek(afile_t *f, uint32_t pos);
uint32_t afile_tell(afile_t *f);
uint32_t afile_size(afile_t *f);
int      afile_sync(afile_t *f);
void     afile_close(afile_t *f);

#endif
