/*
 * wav.h -- WAV (RIFF) reader and writer.
 * Reads PCM 8/16/24/32-bit and IEEE float 32-bit, mono/stereo/multichannel
 * (first two channels are kept), including WAVE_FORMAT_EXTENSIBLE.
 * Output is always int16 interleaved, 1 or 2 channels.
 * wav.h —— WAV（RIFF）读取器与写入器。
 * 可读取 PCM 8/16/24/32 位和 IEEE float 32 位，单声道/立体声/多声道
 * （保留前两个声道），包括 WAVE_FORMAT_EXTENSIBLE。
 * 输出始终为 int16 交错格式，1 或 2 个声道。
 */
#ifndef WAV_H
#define WAV_H

#include "platform.h"
#include "afile.h"

typedef struct {
    afile_t *f;
    uint32_t fs;
    uint16_t ch_file, ch_out, bits, is_float;
    uint32_t data_off, data_bytes, frame_bytes;
    uint32_t total_frames, pos_frames;
} wav_reader_t;

int      wav_open(wav_reader_t *w, afile_t *f);          /* 0 ok, <0 error / 0 成功，<0 出错 */
uint32_t wav_read(wav_reader_t *w, int16_t *out, uint32_t max_frames);
int      wav_seek(wav_reader_t *w, uint32_t frame);

typedef struct {
    afile_t *f;
    uint32_t fs;
    uint16_t ch;
    uint32_t data_bytes;
} wav_writer_t;

int  wav_write_begin(wav_writer_t *w, afile_t *f, uint32_t fs, uint16_t ch);
int  wav_write(wav_writer_t *w, const int16_t *pcm, uint32_t frames);
int  wav_write_end(wav_writer_t *w);                      /* patches the header sizes / 回填文件头中的大小字段 */

#endif
