/*
 * mp3_reader.h -- streaming MP3 file reader on top of minimp3 (CC0, vendored
 * in third_party/minimp3). MPEG-1/2/2.5 Layer III, 8..48 kHz, mono/stereo,
 * CBR and VBR. Seeking uses the Xing/Info TOC when present, otherwise the
 * average bitrate (accurate for CBR, approximate for VBR).
 * mp3_reader.h -- 基于 minimp3（CC0，已内置于 third_party/minimp3）的流式 MP3
 * 文件读取器。支持 MPEG-1/2/2.5 Layer III、8..48 kHz、单声道/立体声、CBR 和 VBR。
 * 定位（seek）时若存在 Xing/Info TOC 则使用它，否则按平均比特率计算
 * （对 CBR 准确，对 VBR 为近似值）。
 *
 * Needs about 16.7 KB of STACK inside mp3dec_decode_frame (minimp3 scratch,
 * measured with clang -Wframe-larger-than). Worst chain incl. callers and an
 * ISR is about 19 KB, so the startup files (committed in keil/RTE/Device/) set Stack_Size = 0x6000 (24 KB,
 * placed in CCM region RW_STACK by keil/AudioBuddy_F429.sct / _F407.sct, which
 * also make the link fail if it is smaller). See docs/keil_setup.md.
 * mp3dec_decode_frame 内部需要约 16.7 KB 的栈（STACK）（minimp3 临时缓冲区，
 * 用 clang -Wframe-larger-than 测得）。包括调用者和一个 ISR 在内的最坏调用链约
 * 19 KB，因此启动文件（已提交在 keil/RTE/Device/ 中）设置 Stack_Size = 0x6000
 * （24 KB，由 keil/AudioBuddy_F429.sct / _F407.sct 放入 CCM 区域 RW_STACK；
 * 若栈更小，这两个分散加载文件也会使链接失败）。参见 docs/keil_setup.md。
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
    uint32_t data_start, data_end;      /* audio byte range (ID3 tags excluded) / 音频字节范围（不含 ID3 标签） */
    uint32_t fs, ch;
    uint32_t avg_kbps;
    uint32_t duration_ms;
    uint64_t pos_frames;                /* decoded frames delivered / 已输出的解码帧数 */
    uint8_t  toc[100];
    int      has_toc;
    uint32_t xing_frames;               /* total MPEG frames from Xing, 0 = unknown / 来自 Xing 的 MPEG 总帧数，0 = 未知 */
    uint32_t samples_per_frame;
    int      eof;
} mp3_reader_t;

int      mp3r_open(mp3_reader_t *m, afile_t *f);       /* 0 ok, <0 error / 0 成功，<0 出错 */
uint32_t mp3r_read(mp3_reader_t *m, int16_t *out, uint32_t max_frames);
int      mp3r_seek_ms(mp3_reader_t *m, uint32_t ms);
uint32_t mp3r_pos_ms(const mp3_reader_t *m);

#endif
