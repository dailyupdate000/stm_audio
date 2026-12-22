/* afile_stdio.c -- afile API on stdio, for PC builds (HOST_BUILD).
 * afile_stdio.c —— 基于 stdio 实现的 afile API，用于 PC 端构建（HOST_BUILD）。 */
#include "afile.h"

int afile_open(afile_t *f, const char *path, int mode)
{
    f->fp = fopen(path, mode == AFILE_WRITE ? "w+b" : "rb");
    if (!f->fp) return -1;
    fseek(f->fp, 0, SEEK_END);
    f->size = (uint32_t)ftell(f->fp);
    fseek(f->fp, 0, SEEK_SET);
    return 0;
}

int32_t afile_read(afile_t *f, void *buf, uint32_t n)        { return (int32_t)fread(buf, 1, n, f->fp); }
int32_t afile_write(afile_t *f, const void *buf, uint32_t n)
{
    int32_t w = (int32_t)fwrite(buf, 1, n, f->fp);
    long pos = ftell(f->fp);
    if ((uint32_t)pos > f->size) f->size = (uint32_t)pos;
    return w;
}
int      afile_seek(afile_t *f, uint32_t pos) { return fseek(f->fp, (long)pos, SEEK_SET) ? -1 : 0; }
uint32_t afile_tell(afile_t *f)               { return (uint32_t)ftell(f->fp); }
uint32_t afile_size(afile_t *f)               { return f->size; }
int      afile_sync(afile_t *f)               { return fflush(f->fp) ? -1 : 0; }
void     afile_close(afile_t *f)              { if (f->fp) fclose(f->fp); f->fp = NULL; }
