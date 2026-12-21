/* mp3_reader.c -- see mp3_reader.h */
/*
 * Streaming MP3 reader: feeds minimp3 from the file in a 4 KB input buffer
 * and hands out decoded int16 frames in any amount. Main loop only (through
 * source.c); never call it from an interrupt.
 *
 * Buffers (all inside mp3_reader_t, which lives in the source_t union):
 *   in[MP3_IN_BUF = 4096]  compressed bytes; in_pos = next unparsed byte.
 *                          4 KB holds at least one whole Layer III frame
 *                          (max ~1.44 KB at 320 kbps / 32 kHz) plus slack.
 *   pcm[1152 * 2]          one decoded MPEG frame (up to 1152 stereo frames);
 *                          pcm_pos = next frame not yet handed out.
 * The decoder itself needs ~16.7 KB of STACK per mp3dec_decode_frame() call
 * (see mp3_reader.h). A HardFault while decoding is often a stack overflow.
 *
 * Byte range: data_start skips an ID3v2 tag at the front; data_end excludes
 * an ID3v1 tag (last 128 bytes). Seeking and durations use this range.
 *
 * Duration and seeking:
 *   - VBR files with a Xing/Info header: frame count -> exact duration, and
 *     the 100-entry TOC maps percent of time -> percent of bytes.
 *   - Otherwise (CBR, or VBR without Xing): bytes / bitrate of the first
 *     frame. Exact for CBR, approximate for VBR.
 * After a seek, minimp3 resynchronises on the next frame header; the first
 * frame or two can be missing their bit reservoir (a short glitch, hidden by
 * the engine's fade-in).
 *
 * HINT: if a file refuses to open (-2/-3), look for junk between the ID3v2
 *       tag and the first frame, or a broken ID3v2 size: mp3r_open gives up
 *       after 64 decode attempts. Re-saving the file usually fixes it.
 * HINT: wrong duration / seek position on VBR files usually means there is
 *       no Xing header; re-encoding with a VBR header (e.g. LAME) fixes it.
 */
#define MINIMP3_IMPLEMENTATION
#include "mp3_reader.h"
#include <string.h>

/* Big-endian u32 (Xing fields are big-endian, unlike RIFF). */
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

/*
 * Move the unparsed tail of in[] to the front and top it up from the file,
 * never reading past data_end (so the ID3v1 tag is never fed to the decoder).
 * Returns the number of bytes added (0 = end of data, read error, or no room:
 * the buffer is already full).
 */
static int refill(mp3_reader_t *m)
{
    uint32_t rem = m->in_len - m->in_pos;
    if (rem && m->in_pos) memmove(m->in, m->in + m->in_pos, rem);
    m->in_len = rem;
    m->in_pos = 0;
    uint32_t file_pos = afile_tell(m->f);
    if (file_pos >= m->data_end) return 0;
    uint32_t want = AB_MIN((uint32_t)MP3_IN_BUF - m->in_len, m->data_end - file_pos);
    int32_t got = afile_read(m->f, m->in + m->in_len, want);
    if (got <= 0) return 0;
    m->in_len += (uint32_t)got;
    return got;
}

/* Xing / Info header inside the first frame: frame count + seek TOC */
/*
 * The tag sits after the 4-byte frame header and the side info (17 or 32
 * bytes, depending on MPEG version and channels), so offsets 4..47 are
 * scanned. Layout after "Xing"/"Info": flags (u32 BE), then optional fields in
 * this order: frames (flag 1), bytes (flag 2), TOC[100] (flag 4).
 * "Info" is what LAME writes for CBR files; the frame count is just as useful.
 */
static void parse_xing(mp3_reader_t *m, const uint8_t *frame, uint32_t len)
{
    for (uint32_t off = 4; off + 120u < len && off < 48u; off++) {
        if (memcmp(frame + off, "Xing", 4) && memcmp(frame + off, "Info", 4)) continue;
        uint32_t flags = be32(frame + off + 4), p = off + 8u;
        if (flags & 1u) { m->xing_frames = be32(frame + p); p += 4; }
        if (flags & 2u) p += 4;                           /* byte count: unused */
        if (flags & 4u) { memcpy(m->toc, frame + p, 100); m->has_toc = 1; }
        return;
    }
}

/* Reset the decoder and both buffers and move the file to byte_pos. Needed
 * after any jump: minimp3 keeps state (bit reservoir, overlap) between frames. */
static void decoder_restart(mp3_reader_t *m, uint32_t byte_pos)
{
    mp3dec_init(&m->dec);
    m->in_len = m->in_pos = 0;
    m->pcm_frames = m->pcm_pos = 0;
    m->eof = 0;
    afile_seek(m->f, byte_pos);
}

/*
 * Open: find the audio byte range, decode until the first real frame to
 * learn rate / channels / bitrate (and read a Xing header from it), compute
 * the duration, then rewind to data_start. Returns 0, -1 (read error),
 * -2 (no frame found) or -3 (no usable format).
 */
int mp3r_open(mp3_reader_t *m, afile_t *f)
{
    uint8_t hdr[10];
    memset(m, 0, sizeof *m);
    m->f = f;
    uint32_t size = afile_size(f);
    if (afile_seek(f, 0) || afile_read(f, hdr, 10) != 10) return -1;

    /* ID3v2 size is "syncsafe": 4 bytes of 7 bits each (the top bit is always
     * 0 so it can never look like an MPEG sync). +10 for the header itself,
     * +10 more if the footer flag (0x10) is set. */
    if (!memcmp(hdr, "ID3", 3)) {                         /* skip ID3v2 tag */
        uint32_t tag = ((uint32_t)(hdr[6] & 0x7F) << 21) | ((uint32_t)(hdr[7] & 0x7F) << 14) |
                       ((uint32_t)(hdr[8] & 0x7F) << 7) | (hdr[9] & 0x7F);
        m->data_start = 10u + tag + ((hdr[5] & 0x10) ? 10u : 0u);
    }
    m->data_end = size;
    if (size > 128u + m->data_start) {                    /* ID3v1 at the end */
        uint8_t t[3];
        afile_seek(f, size - 128u);
        if (afile_read(f, t, 3) == 3 && !memcmp(t, "TAG", 3)) m->data_end = size - 128u;
    }

    /* decode until the first real frame to learn the format */
    /* minimp3 contract: frame_bytes == 0 means "need more data"; otherwise
     * skip frame_bytes (a decoded frame, or junk before a sync). samples > 0
     * means PCM was produced; hz > 0 means a valid header was parsed. */
    decoder_restart(m, m->data_start);
    mp3dec_frame_info_t info;
    for (int tries = 0; tries < 64; tries++) {
        if (m->in_len - m->in_pos < 2048u) refill(m);
        if (m->in_len == m->in_pos) return -2;
        int samples = mp3dec_decode_frame(&m->dec, m->in + m->in_pos, (int)(m->in_len - m->in_pos), m->pcm, &info);
        if (info.frame_bytes == 0) { if (!refill(m)) return -2; continue; }
        if (info.hz) {
            if (!m->fs) parse_xing(m, m->in + m->in_pos + info.frame_offset,
                                   m->in_len - m->in_pos - (uint32_t)info.frame_offset);
            m->fs = (uint32_t)info.hz;
            m->ch = (uint32_t)info.channels;
            m->avg_kbps = (uint32_t)info.bitrate_kbps;
            if (samples) { m->samples_per_frame = (uint32_t)samples; break; }
        }
        m->in_pos += (uint32_t)info.frame_bytes;
    }
    if (!m->fs || !m->ch) return -3;
    if (m->ch > 2u) m->ch = 2u;
    /* Layer III: 1152 samples per frame for MPEG-1 (32/44.1/48 kHz), 576 for
     * MPEG-2 / 2.5 (lower rates). */
    if (!m->samples_per_frame) m->samples_per_frame = m->fs >= 32000u ? 1152u : 576u;

    /* Duration: exact from the Xing frame count (and then a true average
     * bitrate for seeking), else bytes * 8 / kbps = ms (kbps = bits per ms). */
    uint32_t bytes = m->data_end - m->data_start;
    if (m->xing_frames) {
        uint64_t total = (uint64_t)m->xing_frames * m->samples_per_frame;
        m->duration_ms = (uint32_t)(total * 1000u / m->fs);
        if (m->duration_ms) m->avg_kbps = (uint32_t)((uint64_t)bytes * 8u / m->duration_ms);
    } else if (m->avg_kbps) {
        m->duration_ms = (uint32_t)((uint64_t)bytes * 8u / m->avg_kbps);
    }

    decoder_restart(m, m->data_start);
    return 0;
}

/*
 * Decode the next frame with audio into m->pcm. Returns 1 on success, 0 at
 * the end (sets eof). The guard limits the work per call to 32 attempts so a
 * damaged file cannot stall the main loop (and the audio) for long.
 */
static int decode_next(mp3_reader_t *m)
{
    mp3dec_frame_info_t info;
    for (int guard = 0; guard < 32; guard++) {
        /* keep at least 2 KB buffered: more than one maximum-size frame */
        if (m->in_len - m->in_pos < 2048u) refill(m);
        if (m->in_len == m->in_pos) { m->eof = 1; return 0; }
        int samples = mp3dec_decode_frame(&m->dec, m->in + m->in_pos, (int)(m->in_len - m->in_pos), m->pcm, &info);
        if (info.frame_bytes == 0) {                       /* no frame in the buffer */
            /* A FULL buffer without a complete frame cannot be fixed by
             * reading more (refill() has no room and would return 0, which
             * used to end the track): it is garbage or a bogus frame
             * header, so drop it and resync on the next 4 KB. Only a
             * not-yet-full buffer is worth topping up. */
            if (m->in_len - m->in_pos >= MP3_IN_BUF) { m->in_pos = m->in_len; continue; }   /* garbage: drop */
            if (!refill(m)) { m->eof = 1; return 0; }
            continue;
        }
        m->in_pos += (uint32_t)info.frame_bytes;
        if (samples <= 0) continue;                        /* ID3 / skipped frame */
        /* adapt channel count if the stream switches mono <-> stereo */
        /* The output format is fixed at open (m->ch), because the rest of the
         * pipeline was set up for it. Mono -> stereo is widened in place
         * backwards (pcm[] has room for 1152 stereo frames); stereo -> mono
         * averages L and R. */
        if ((uint32_t)info.channels != m->ch) {
            if (info.channels == 1) {
                for (int i = samples - 1; i >= 0; i--) { m->pcm[2 * i] = m->pcm[i]; m->pcm[2 * i + 1] = m->pcm[i]; }
            } else {
                for (int i = 0; i < samples; i++) m->pcm[i] = (int16_t)(((int32_t)m->pcm[2 * i] + m->pcm[2 * i + 1]) / 2);
            }
        }
        m->pcm_frames = (uint32_t)samples;
        m->pcm_pos = 0;
        return 1;
    }
    return 0;
}

/* Copy up to max_frames decoded frames (m->ch channels interleaved) to out,
 * decoding as needed. Fewer than max_frames means end of file. One call may
 * decode several MPEG frames (1152 or 576 frames of audio each). */
uint32_t mp3r_read(mp3_reader_t *m, int16_t *out, uint32_t max_frames)
{
    uint32_t done = 0;
    while (done < max_frames) {
        if (m->pcm_pos >= m->pcm_frames) {
            if (m->eof || !decode_next(m)) break;
        }
        uint32_t n = AB_MIN(m->pcm_frames - m->pcm_pos, max_frames - done);
        memcpy(out + done * m->ch, m->pcm + m->pcm_pos * m->ch, n * m->ch * sizeof(int16_t));
        m->pcm_pos += n;
        done += n;
    }
    m->pos_frames += done;
    return done;
}

/*
 * Seek by estimating a byte offset, then restart the decoder there.
 *   With TOC: toc[i] is the byte position (in 1/256 of the file) at i % of
 *   the duration; interpolate linearly between toc[i] and toc[i+1].
 *   Without: offset = ms * kbps / 8 (kbps = bits per ms, / 8 = bytes).
 * pos_frames is set to the requested time, not the true landing point, so
 * on VBR without TOC the reported position can be off by a few seconds.
 */
int mp3r_seek_ms(mp3_reader_t *m, uint32_t ms)
{
    if (m->duration_ms && ms > m->duration_ms) ms = m->duration_ms;
    uint32_t bytes = m->data_end - m->data_start, off;
    if (m->has_toc && m->duration_ms) {
        float pct = 100.0f * (float)ms / (float)m->duration_ms;
        int i = (int)pct;
        if (i > 99) i = 99;
        float a = m->toc[i], b = i < 99 ? m->toc[i + 1] : 256.0f;
        float x = a + (b - a) * (pct - (float)i);
        off = (uint32_t)(x / 256.0f * (float)bytes);
    } else {
        off = (uint32_t)((uint64_t)ms * m->avg_kbps / 8u);
    }
    if (off > bytes) off = bytes;
    decoder_restart(m, m->data_start + off);
    m->pos_frames = (uint64_t)ms * m->fs / 1000u;
    return 0;
}

uint32_t mp3r_pos_ms(const mp3_reader_t *m)
{
    return m->fs ? (uint32_t)(m->pos_frames * 1000u / m->fs) : 0u;
}
