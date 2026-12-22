/*
 * mp3_reader.h -- streaming MP3 file reader on top of minimp3 (CC0, vendored
 * in third_party/minimp3). MPEG-1/2/2.5 Layer III, 8..48 kHz, mono/stereo,
 * CBR and VBR. Seeking uses the Xing/Info TOC when present, otherwise the
 * average bitrate (accurate for CBR, approximate for VBR).
 *
 * Needs about 16.7 KB of STACK inside mp3dec_decode_frame (minimp3 scratch,
 * measured with clang -Wframe-larger-than). Worst chain incl. callers and an
 * ISR is about 19 KB, so the startup files (committed in keil/RTE/Device/) set Stack_Size = 0x6000 (24 KB,
 * placed in CCM region RW_STACK by keil/AudioBuddy_F429.sct / _F407.sct, which
 * also make the link fail if it is smaller). See docs/keil_setup.md.
 */
#ifndef MP3_READER_H
#define MP3_READER_H

#include "platform.h"
#include "afile.h"
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"

#define MP3_IN_BUF   4096u
#define MP3_MAX_PCM  (1152u * 2u)

typedef struct {
    afile_t *f;
    mp3dec_t dec;
    uint8_t  in[MP3_IN_BUF];
    uint32_t in_len, in_pos;
    int16_t  pcm[MP3_MAX_PCM];
    uint32_t pcm_frames, pcm_pos;
    uint32_t data_start, data_end;      /* audio byte range (ID3 tags excluded) */
    uint32_t fs, ch;
    uint32_t avg_kbps;
    uint32_t duration_ms;
    uint64_t pos_frames;                /* decoded frames delivered */
    uint8_t  toc[100];
    int      has_toc;
    uint32_t xing_frames;               /* total MPEG frames from Xing, 0 = unknown */
    uint32_t samples_per_frame;
    int      eof;
} mp3_reader_t;

int      mp3r_open(mp3_reader_t *m, afile_t *f);       /* 0 ok, <0 error */
uint32_t mp3r_read(mp3_reader_t *m, int16_t *out, uint32_t max_frames);
int      mp3r_seek_ms(mp3_reader_t *m, uint32_t ms);
uint32_t mp3r_pos_ms(const mp3_reader_t *m);

#endif
