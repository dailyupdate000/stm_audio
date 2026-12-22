/* wav.c -- see wav.h */
/* wav.c —— 见 wav.h */
/*
 * WAV (RIFF) reader for playback and minimal writer for the recorder.
 * Main loop only (called through source.c and recorder.c); file access goes
 * through afile.h, so the same code runs on the PC tests.
 * 用于播放的 WAV（RIFF）读取器，以及供录音使用的最小化写入器。
 * 仅限主循环（经由 source.c 和 recorder.c 调用）；文件访问通过 afile.h 进行，
 * 因此同一份代码也能在 PC 测试中运行。
 *
 * RIFF layout: "RIFF" <size> "WAVE", then chunks of <4-char id><u32 LE
 * length><payload, padded to an even length>. We need "fmt " (format) and
 * "data" (samples); every other chunk (LIST, fact, bext, ...) is skipped.
 * All numbers are little-endian; rd16/rd32 read them byte by byte, so the
 * code does not depend on host endianness or alignment.
 * RIFF 布局："RIFF" <size> "WAVE"，之后是一系列块（chunk），格式为
 * <4 字符 id><u32 小端长度><有效载荷，填充到偶数长度>。我们需要 "fmt "（格式）
 * 和 "data"（样本）；其他所有块（LIST、fact、bext 等）都会被跳过。
 * 所有数值均为小端；rd16/rd32 逐字节读取，因此代码不依赖主机的字节序或对齐方式。
 *
 * Reader output: int16 interleaved, 1 or 2 channels. Channels 3+ of a
 * multichannel file are dropped (only the first two are read). Sample
 * conversion keeps the top 16 bits (24/32-bit: truncation, no dither).
 * 读取器输出：交错的 int16，1 或 2 个声道。多声道文件的第 3 及以后的声道
 * 会被丢弃（只读取前两个）。样本转换保留最高 16 位（24/32 位：截断，不加抖动）。
 *
 * HINT: to support another PCM-like format, extend the tag check in
 *       wav_open() and conv_sample(). Compressed formats (ADPCM, A-law, ...)
 *       need a real decoder: add it as its own reader in source.c instead.
 * 提示：要支持另一种类 PCM 格式，请扩展 wav_open() 中的格式标签检查以及
 *       conv_sample()。压缩格式（ADPCM、A-law 等）需要真正的解码器：
 *       应在 source.c 中将其作为独立的读取器加入。
 * HINT: a negative wav_open() result tells where parsing stopped:
 *       -1 read error, -2 not RIFF/WAVE, -3 chunk header read failed,
 *       -4 bad fmt chunk, -5 unsupported format, -6 data before fmt,
 *       -7 no data chunk.
 * 提示：wav_open() 返回负值时表示解析停在了哪里：
 *       -1 读取错误，-2 不是 RIFF/WAVE，-3 读取块头失败，
 *       -4 fmt 块错误，-5 不支持的格式，-6 data 块出现在 fmt 之前，
 *       -7 没有 data 块。
 */
#include "wav.h"
#include <string.h>

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/*
 * Parse the header of an already open file and position it at the first
 * sample. Fills fs, ch_file, ch_out, bits, is_float, data_off, data_bytes,
 * frame_bytes and total_frames. Returns 0 or a negative code (see top).
 * fmt[40] holds the longest fmt chunk we read: 40 bytes covers
 * WAVE_FORMAT_EXTENSIBLE (its SubFormat GUID starts at offset 24).
 * 解析一个已打开文件的文件头，并将文件位置定位到第一个样本。填写 fs、ch_file、
 * ch_out、bits、is_float、data_off、data_bytes、frame_bytes 和 total_frames。
 * 返回 0 或负的错误码（见文件开头）。fmt[40] 存放我们读取的最长 fmt 块：
 * 40 字节足以覆盖 WAVE_FORMAT_EXTENSIBLE（其 SubFormat GUID 从偏移 24 开始）。
 */
int wav_open(wav_reader_t *w, afile_t *f)
{
    uint8_t h[12], ck[8], fmt[40];
    memset(w, 0, sizeof *w);
    w->f = f;
    if (afile_seek(f, 0) || afile_read(f, h, 12) != 12) return -1;
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -2;

    /* Walk the chunk list by file offset until "data" is found. */
    /* 按文件偏移遍历块列表，直到找到 "data"。 */
    uint32_t pos = 12, fsize = afile_size(f);
    int have_fmt = 0;
    while (pos + 8u <= fsize) {
        if (afile_seek(f, pos) || afile_read(f, ck, 8) != 8) return -3;
        uint32_t len = rd32(ck + 4);
        if (!memcmp(ck, "fmt ", 4)) {
            /* fmt: tag(2) channels(2) rate(4) byte_rate(4) block_align(2)
             * bits(2) [cb_size(2) valid_bits(2) channel_mask(4) GUID(16)]
             * fmt 块各字段（括号内为字节数）：格式标签、声道数、采样率、字节率、
             * 块对齐、位数，方括号内为 EXTENSIBLE 格式的扩展字段。 */
            uint32_t n = len < sizeof fmt ? len : sizeof fmt;
            if (n < 16u || afile_read(f, fmt, n) != (int32_t)n) return -4;
            uint16_t tag = rd16(fmt);
            w->ch_file = rd16(fmt + 2);
            w->fs = rd32(fmt + 4);
            w->bits = rd16(fmt + 14);
            /* tag 1 = PCM, 3 = IEEE float, 0xFFFE = EXTENSIBLE (real tag is
             * the first 2 bytes of the SubFormat GUID)
             * 格式标签 1 = PCM，3 = IEEE 浮点，0xFFFE = EXTENSIBLE
             * （真实的格式标签是 SubFormat GUID 的前 2 个字节） */
            if (tag == 0xFFFEu && n >= 26u) tag = rd16(fmt + 24);   /* EXTENSIBLE sub-format / EXTENSIBLE 子格式 */
            if (tag == 3u) w->is_float = 1;
            else if (tag != 1u) return -5;                          /* compressed WAV: unsupported / 压缩的 WAV：不支持 */
            if (w->is_float && w->bits != 32u) return -5;
            if (w->bits != 8u && w->bits != 16u && w->bits != 24u && w->bits != 32u) return -5;
            if (w->ch_file == 0u || w->fs == 0u) return -5;
            have_fmt = 1;
        } else if (!memcmp(ck, "data", 4)) {
            if (!have_fmt) return -6;
            w->data_off = pos + 8u;
            w->data_bytes = len;
            /* "Data runs to the end of the file" when the size is unknown or
             * wrong: 0 (a recording cut off before wav_write_end patched the
             * header), 0xFFFFFFFF (streaming writers) or more than the file
             * holds (truncated copy). Compared against the bytes left, not
             * as data_off + len, which could wrap around 2^32.
             * 当大小未知或错误时，视为“数据一直延续到文件末尾”：0（录音在
             * wav_write_end 修补文件头之前被中断）、0xFFFFFFFF（流式写入器）
             * 或大于文件实际容量（被截断的副本）。与剩余字节数比较，
             * 而不是计算 data_off + len，因为后者可能在 2^32 处回绕。 */
            if (len == 0u || len > fsize - w->data_off) w->data_bytes = fsize - w->data_off;
            break;
        }
        /* A chunk that reaches the end of the file cannot be followed by
         * "data": stop. This also keeps pos + 8 + len + pad below fsize, so pos
         * strictly grows and never wraps (a corrupt length cannot make the
         * walk loop forever).
         * 延伸到文件末尾的块之后不可能再有 "data"：停止。这也保证
         * pos + 8 + len + pad 小于 fsize，因此 pos 严格递增且不会回绕
         * （损坏的长度值不会让遍历陷入死循环）。 */
        if (len >= fsize - pos - 8u) break;
        pos += 8u + len + (len & 1u);                                /* chunks are word aligned / 块按字（2 字节）对齐 */
    }
    if (!w->data_off) return -7;
    /* bytes per frame in the FILE (all channels), even if only 2 are kept */
    /* 文件中每帧的字节数（包含所有声道），即使只保留 2 个声道 */
    w->frame_bytes = (uint32_t)w->ch_file * (w->bits / 8u);
    w->ch_out = w->ch_file >= 2u ? 2u : 1u;
    w->total_frames = w->data_bytes / w->frame_bytes;
    return afile_seek(f, w->data_off);
}

/*
 * One file sample (little-endian, `bits` wide) -> int16.
 *   8-bit:  unsigned, 128 = silence -> subtract 128, scale by 256.
 *   24-bit: keep the top two bytes (p[1], p[2]), drop the low byte.
 *   32-bit int: keep the top two bytes (p[2], p[3]).
 *   32-bit float: nominal range -1..+1, scale by 32767 and saturate (float
 *   files may legally exceed 1.0).
 * 将一个文件样本（小端，宽度为 `bits`）转换为 int16。
 *   8 位：无符号，128 = 静音 -> 减去 128，再乘以 256。
 *   24 位：保留最高两个字节（p[1]、p[2]），丢弃最低字节。
 *   32 位整数：保留最高两个字节（p[2]、p[3]）。
 *   32 位浮点：标称范围 -1..+1，乘以 32767 并饱和处理（浮点文件的值
 *   合法地可以超过 1.0）。
 */
static int16_t conv_sample(const wav_reader_t *w, const uint8_t *p)
{
    switch (w->bits) {
    case 8:  return (int16_t)(((int)p[0] - 128) << 8);
    case 16: return (int16_t)rd16(p);
    case 24: return (int16_t)(p[1] | (p[2] << 8));
    default:
        if (w->is_float) {
            float v;
            /* memcpy instead of a cast: p may be unaligned */
            /* 用 memcpy 而不是强制类型转换：p 可能未对齐 */
            memcpy(&v, p, 4);
            int32_t s = (int32_t)(v * 32767.0f);
            return ab_sat16(s);
        }
        return (int16_t)(p[2] | (p[3] << 8));
    }
}

/*
 * Read up to max_frames frames into out (ch_out channels interleaved).
 * Reads the file in pieces of at most 1 KB (the buffer is on the stack) so a
 * call stays short; returns fewer frames only at the end of the data or on a
 * read error.
 * 读取最多 max_frames 帧到 out 中（ch_out 个声道交错存放）。
 * 每次最多读取 1 KB 文件数据（缓冲区在栈上），使单次调用保持短小；
 * 只有在数据结束或读取出错时才会返回较少的帧。
 */
uint32_t wav_read(wav_reader_t *w, int16_t *out, uint32_t max_frames)
{
    uint8_t buf[1024];
    uint32_t done = 0, bps = w->bits / 8u;
    while (done < max_frames && w->pos_frames < w->total_frames) {
        uint32_t n = AB_MIN(max_frames - done, w->total_frames - w->pos_frames);
        n = AB_MIN(n, (uint32_t)sizeof buf / w->frame_bytes);
        if (n == 0u) break;
        int32_t got = afile_read(w->f, buf, n * w->frame_bytes);
        if (got <= 0) break;
        n = (uint32_t)got / w->frame_bytes;
        for (uint32_t i = 0; i < n; i++) {
            const uint8_t *fr = buf + i * w->frame_bytes;
            for (uint32_t c = 0; c < w->ch_out; c++)
                out[(done + i) * w->ch_out + c] = conv_sample(w, fr + c * bps);
        }
        done += n;
        w->pos_frames += n;
        /* short read of less than one frame: the file ended mid-frame */
        /* 读到的数据不足一帧：文件在帧中间结束 */
        if ((uint32_t)got < w->frame_bytes) break;
    }
    return done;
}

/* Seek to a frame index (sample exact; clamped to the end). */
/* 定位到指定帧索引（精确到样本；超出时限制在末尾）。 */
int wav_seek(wav_reader_t *w, uint32_t frame)
{
    if (frame > w->total_frames) frame = w->total_frames;
    w->pos_frames = frame;
    return afile_seek(w->f, w->data_off + frame * w->frame_bytes);
}

/* ---------------- writer ------------------------------------------------- */

/*
 * The canonical 44-byte header for 16-bit PCM:
 *   0 "RIFF", 4 riff size (36 + data), 8 "WAVE", 12 "fmt ", 16 fmt size 16,
 *   20 tag 1, 22 channels, 24 rate, 28 byte rate, 32 block align, 34 bits 16,
 *   36 "data", 40 data size.
 * 16 位 PCM 的标准 44 字节文件头（数字为字节偏移）：
 *   0 "RIFF"，4 riff 大小（36 + 数据），8 "WAVE"，12 "fmt "，16 fmt 大小 16，
 *   20 格式标签 1，22 声道数，24 采样率，28 字节率，32 块对齐，34 位数 16，
 *   36 "data"，40 数据大小。
 */
static void make_header(uint8_t *h, uint32_t fs, uint16_t ch, uint32_t data_bytes)
{
    memcpy(h, "RIFF", 4);  wr32(h + 4, 36u + data_bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    wr32(h + 16, 16);      wr16(h + 20, 1);  wr16(h + 22, ch);
    wr32(h + 24, fs);      wr32(h + 28, fs * ch * 2u);
    wr16(h + 32, (uint16_t)(ch * 2u)); wr16(h + 34, 16);
    memcpy(h + 36, "data", 4); wr32(h + 40, data_bytes);
}

/* Write a header with size 0 (patched by wav_write_end). f must be a fresh
 * file opened for writing. Returns 0 or -1.
 * 写入一个大小为 0 的文件头（稍后由 wav_write_end 修补）。f 必须是以写方式
 * 新打开的文件。返回 0 或 -1。 */
int wav_write_begin(wav_writer_t *w, afile_t *f, uint32_t fs, uint16_t ch)
{
    uint8_t h[44];
    w->f = f; w->fs = fs; w->ch = ch; w->data_bytes = 0;
    make_header(h, fs, ch, 0);
    return afile_write(f, h, 44) == 44 ? 0 : -1;
}

/* Append frames (int16 interleaved, written as raw bytes). Returns 0 or -1.
 * HINT: on the SD card, write in multiples of 512 bytes (the recorder uses
 *       4 KB) so FatFs can write whole sectors without read-modify-write.
 * 追加帧（交错的 int16，按原始字节写入）。返回 0 或 -1。
 * 提示：在 SD 卡上，请按 512 字节的整数倍写入（录音模块使用 4 KB），
 *       这样 FatFs 可以整扇区写入，无需“读-改-写”。 */
int wav_write(wav_writer_t *w, const int16_t *pcm, uint32_t frames)
{
    uint32_t bytes = frames * w->ch * 2u;           /* little-endian target and host / 目标机和主机均为小端 */
    int32_t n = afile_write(w->f, pcm, bytes);
    if (n > 0) w->data_bytes += (uint32_t)n;
    return n == (int32_t)bytes ? 0 : -1;
}

/* Rewrite the header with the final sizes, return to the end and sync, so
 * the file is valid even if the caller never closes it (power loss).
 * Until this runs, the header says 0 bytes of data.
 * 用最终大小重写文件头，回到文件末尾并同步，这样即使调用者从未关闭文件
 * （断电），文件也是有效的。在此函数运行之前，文件头中的数据大小为 0 字节。 */
int wav_write_end(wav_writer_t *w)
{
    uint8_t h[44];
    make_header(h, w->fs, w->ch, w->data_bytes);
    uint32_t end = afile_tell(w->f);
    if (afile_seek(w->f, 0) || afile_write(w->f, h, 44) != 44) return -1;
    afile_seek(w->f, end);
    return afile_sync(w->f);
}
