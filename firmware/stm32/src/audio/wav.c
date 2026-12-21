/* wav.c -- see wav.h */
/*
 * WAV (RIFF) reader for playback and minimal writer for the recorder.
 * Main loop only (called through source.c and recorder.c); file access goes
 * through afile.h, so the same code runs on the PC tests.
 *
 * RIFF layout: "RIFF" <size> "WAVE", then chunks of <4-char id><u32 LE
 * length><payload, padded to an even length>. We need "fmt " (format) and
 * "data" (samples); every other chunk (LIST, fact, bext, ...) is skipped.
 * All numbers are little-endian; rd16/rd32 read them byte by byte, so the
 * code does not depend on host endianness or alignment.
 *
 * Reader output: int16 interleaved, 1 or 2 channels. Channels 3+ of a
 * multichannel file are dropped (only the first two are read). Sample
 * conversion keeps the top 16 bits (24/32-bit: truncation, no dither).
 *
 * HINT: to support another PCM-like format, extend the tag check in
 *       wav_open() and conv_sample(). Compressed formats (ADPCM, A-law, ...)
 *       need a real decoder: add it as its own reader in source.c instead.
 * HINT: a negative wav_open() result tells where parsing stopped:
 *       -1 read error, -2 not RIFF/WAVE, -3 chunk header read failed,
 *       -4 bad fmt chunk, -5 unsupported format, -6 data before fmt,
 *       -7 no data chunk.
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
 */
int wav_open(wav_reader_t *w, afile_t *f)
{
    uint8_t h[12], ck[8], fmt[40];
    memset(w, 0, sizeof *w);
    w->f = f;
    if (afile_seek(f, 0) || afile_read(f, h, 12) != 12) return -1;
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -2;

    /* Walk the chunk list by file offset until "data" is found. */
    uint32_t pos = 12, fsize = afile_size(f);
    int have_fmt = 0;
    while (pos + 8u <= fsize) {
        if (afile_seek(f, pos) || afile_read(f, ck, 8) != 8) return -3;
        uint32_t len = rd32(ck + 4);
        if (!memcmp(ck, "fmt ", 4)) {
            /* fmt: tag(2) channels(2) rate(4) byte_rate(4) block_align(2)
             * bits(2) [cb_size(2) valid_bits(2) channel_mask(4) GUID(16)] */
            uint32_t n = len < sizeof fmt ? len : sizeof fmt;
            if (n < 16u || afile_read(f, fmt, n) != (int32_t)n) return -4;
            uint16_t tag = rd16(fmt);
            w->ch_file = rd16(fmt + 2);
            w->fs = rd32(fmt + 4);
            w->bits = rd16(fmt + 14);
            /* tag 1 = PCM, 3 = IEEE float, 0xFFFE = EXTENSIBLE (real tag is
             * the first 2 bytes of the SubFormat GUID) */
            if (tag == 0xFFFEu && n >= 26u) tag = rd16(fmt + 24);   /* EXTENSIBLE sub-format */
            if (tag == 3u) w->is_float = 1;
            else if (tag != 1u) return -5;                          /* compressed WAV: unsupported */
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
             * as data_off + len, which could wrap around 2^32. */
            if (len == 0u || len > fsize - w->data_off) w->data_bytes = fsize - w->data_off;
            break;
        }
        /* A chunk that reaches the end of the file cannot be followed by
         * "data": stop. This also keeps pos + 8 + len + pad below fsize, so pos
         * strictly grows and never wraps (a corrupt length cannot make the
         * walk loop forever). */
        if (len >= fsize - pos - 8u) break;
        pos += 8u + len + (len & 1u);                                /* chunks are word aligned */
    }
    if (!w->data_off) return -7;
    /* bytes per frame in the FILE (all channels), even if only 2 are kept */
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
        if ((uint32_t)got < w->frame_bytes) break;
    }
    return done;
}

/* Seek to a frame index (sample exact; clamped to the end). */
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
 * file opened for writing. Returns 0 or -1. */
int wav_write_begin(wav_writer_t *w, afile_t *f, uint32_t fs, uint16_t ch)
{
    uint8_t h[44];
    w->f = f; w->fs = fs; w->ch = ch; w->data_bytes = 0;
    make_header(h, fs, ch, 0);
    return afile_write(f, h, 44) == 44 ? 0 : -1;
}

/* Append frames (int16 interleaved, written as raw bytes). Returns 0 or -1.
 * HINT: on the SD card, write in multiples of 512 bytes (the recorder uses
 *       4 KB) so FatFs can write whole sectors without read-modify-write. */
int wav_write(wav_writer_t *w, const int16_t *pcm, uint32_t frames)
{
    uint32_t bytes = frames * w->ch * 2u;           /* little-endian target and host */
    int32_t n = afile_write(w->f, pcm, bytes);
    if (n > 0) w->data_bytes += (uint32_t)n;
    return n == (int32_t)bytes ? 0 : -1;
}

/* Rewrite the header with the final sizes, return to the end and sync, so
 * the file is valid even if the caller never closes it (power loss).
 * Until this runs, the header says 0 bytes of data. */
int wav_write_end(wav_writer_t *w)
{
    uint8_t h[44];
    make_header(h, w->fs, w->ch, w->data_bytes);
    uint32_t end = afile_tell(w->f);
    if (afile_seek(w->f, 0) || afile_write(w->f, h, 44) != 44) return -1;
    afile_seek(w->f, end);
    return afile_sync(w->f);
}
