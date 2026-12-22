/*
 * abtool -- run the firmware's audio algorithms on your PC, offline.
 *
 * It compiles the SAME C files as the STM32 firmware (HOST_BUILD), so what
 * you hear / measure here is what the device does. Use it to tune the speed
 * changer and the practice comparison with your own recordings.
 * abtool —— 在 PC 上离线运行固件的音频算法。
 * 它编译的是与 STM32 固件完全相同的 C 文件（HOST_BUILD），因此你在这里听到 /
 * 测量到的就是设备实际的行为。可用自己的录音来调校变速器（变速不变调）和练习
 * 比较算法。
 *
 *   abtool info     <file.wav|file.mp3>
 *   abtool decode   <in.mp3|in.wav> <out.wav>
 *   abtool stretch  <in> <out.wav> <speed 0.5..2.0>
 *   abtool phrases  <in>                        list sentence boundaries
 *   abtool compare  <reference> <attempt> [sensitivity] [ref_start_ms ref_end_ms]
 *
 * Build: powershell -File tests\host\build.ps1   -> build\host\abtool.exe
 * 上面的命令依次为：info 显示文件信息，decode 解码为 WAV，stretch 变速（速度
 * 0.5..2.0），phrases 列出句子边界，compare 比较参考录音与尝试录音（可选灵敏度
 * 以及参考录音的起止时间 ms）。
 * 构建：powershell -File tests\host\build.ps1   -> build\host\abtool.exe
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "source.h"
#include "timestretch.h"
#include "resampler.h"
#include "features.h"
#include "vad.h"
#include "compare.h"

static source_t    g_src;
static ts_t        g_ts;
static resampler_t g_rs;
static int16_t     g_in[4096 * 2], g_out[8192 * 2], g_mono[8192];

static int open_src(const char *path)
{
    int r = source_open(&g_src, path);
    if (r) { fprintf(stderr, "cannot open %s (error %d): not a WAV/MP3 file?\n", path, r); return -1; }
    return 0;
}

static int cmd_info(const char *path)
{
    if (open_src(path)) return 1;
    printf("file      : %s\n", path);
    printf("type      : %s\n", g_src.type == SRC_MP3 ? "MP3" : "WAV");
    printf("rate      : %u Hz\n", g_src.fs);
    printf("channels  : %u\n", g_src.ch);
    printf("duration  : %u.%03u s\n", g_src.duration_ms / 1000, g_src.duration_ms % 1000);
    if (g_src.type == SRC_MP3)
        printf("bitrate   : %u kbps%s\n", g_src.u.mp3.avg_kbps, g_src.u.mp3.has_toc ? " (VBR, Xing TOC)" : "");
    source_close(&g_src);
    return 0;
}

static int write_open(afile_t *f, wav_writer_t *w, const char *path, uint32_t fs, uint16_t ch)
{
    if (afile_open(f, path, AFILE_WRITE)) { fprintf(stderr, "cannot create %s\n", path); return -1; }
    return wav_write_begin(w, f, fs, ch);
}

static int cmd_decode(const char *in, const char *out)
{
    afile_t of; wav_writer_t w;
    if (open_src(in) || write_open(&of, &w, out, g_src.fs, (uint16_t)g_src.ch)) return 1;
    uint32_t n, total = 0;
    while ((n = source_read(&g_src, g_in, 4096)) > 0) { wav_write(&w, g_in, n); total += n; }
    wav_write_end(&w); afile_close(&of); source_close(&g_src);
    printf("decoded %u frames\n", total);
    return 0;
}

static int cmd_stretch(const char *in, const char *out, float speed)
{
    afile_t of; wav_writer_t w;
    if (open_src(in)) return 1;
    if (g_src.fs > TS_MAX_FS) { fprintf(stderr, "sample rate above %u Hz not supported\n", TS_MAX_FS); return 1; }
    if (write_open(&of, &w, out, g_src.fs, (uint16_t)g_src.ch)) return 1;
    ts_init(&g_ts, g_src.fs, g_src.ch);
    ts_set_speed(&g_ts, speed);
    uint32_t pend = 0, pos = 0, total = 0;
    int eof = 0;
    for (;;) {
        if (!eof && pend == 0) {
            pend = source_read(&g_src, g_in, 1024); pos = 0;
            if (!pend) { eof = 1; ts_flush(&g_ts); }
        }
        if (pend) { uint32_t k = ts_push(&g_ts, g_in + pos * g_src.ch, pend); pos += k; pend -= k; }
        uint32_t m = ts_pull(&g_ts, g_out, 4096);
        if (m) { wav_write(&w, g_out, m); total += m; }
        else if (eof) break;
    }
    wav_write_end(&w); afile_close(&of); source_close(&g_src);
    printf("speed %.2f: %u frames written (%.2f s)\n", ts_get_speed(&g_ts), total, (double)total / g_src.fs);
    return 0;
}

/* decode, mix to mono, resample to 16 kHz, optionally only [start_ms, end_ms)
 * 解码、混合为单声道、重采样到 16 kHz，可选只处理 [start_ms, end_ms) */
static uint32_t features_of(const char *path, feat_frame_t *f, uint32_t cap, uint32_t start_ms, uint32_t end_ms)
{
    if (open_src(path)) return 0;
    if (start_ms) source_seek_ms(&g_src, start_ms);
    rs_init(&g_rs, g_src.fs, FEAT_FS, 1);
    feat_stream_t fs;
    feat_init(&fs, f, cap);
    uint64_t limit = end_ms > start_ms ? (uint64_t)(end_ms - start_ms) * g_src.fs / 1000u : UINT64_MAX, done = 0;
    uint32_t n;
    while (done < limit && (n = source_read(&g_src, g_in, 2048)) > 0) {
        if (done + n > limit) n = (uint32_t)(limit - done);
        done += n;
        rs_mix_mono(g_in, n, g_src.ch, g_mono);
        uint32_t used = 0;
        while (used < n) {
            uint32_t u, m = rs_process(&g_rs, g_mono + used, n - used, g_out, 8192, &u);
            feat_push(&fs, g_out, m);
            used += u;
        }
    }
    source_close(&g_src);
    if (fs.dropped) fprintf(stderr, "warning: %s longer than %u frames, %u frames ignored\n", path, cap, fs.dropped);
    return fs.count;
}

static int cmd_phrases(const char *path)
{
    if (open_src(path)) return 1;
    phrase_tracker_t pt;
    phrase_init(&pt, g_src.fs);
    phrase_evt_t ev[8];
    uint32_t n, idx = 0;
    uint64_t start = 0;
    while ((n = source_read(&g_src, g_in, 2048)) > 0) {
        rs_mix_mono(g_in, n, g_src.ch, g_mono);
        int k = phrase_feed(&pt, g_mono, n, ev, 8);
        for (int j = 0; j < k; j++) {
            if (ev[j].type == PHRASE_EVT_START) start = ev[j].pos;
            else printf("phrase %3u: %8.3f s - %8.3f s  (%.2f s)\n", ++idx,
                        (double)start / g_src.fs, (double)ev[j].pos / g_src.fs, (double)(ev[j].pos - start) / g_src.fs);
        }
    }
    if (pt.in_speech) printf("phrase %3u: %8.3f s - end\n", ++idx, (double)start / g_src.fs);
    source_close(&g_src);
    return 0;
}

static feat_frame_t g_fr[FEAT_MAX_REF], g_fu[FEAT_MAX_USER];

static int cmd_compare(const char *ref, const char *user, float sens, uint32_t s_ms, uint32_t e_ms)
{
    uint32_t nr = features_of(ref, g_fr, FEAT_MAX_REF, s_ms, e_ms);
    uint32_t nu = features_of(user, g_fu, FEAT_MAX_USER, 0, 0);
    cmp_config_t cfg = cmp_default_config;
    cfg.sensitivity = sens;
    cmp_result_t r;
    int st = compare_run(g_fr, nr, g_fu, nu, &cfg, &r);
    if (st == CMP_NO_SPEECH_USER) { printf("No speech found in the attempt.\n"); return 2; }
    if (st == CMP_NO_SPEECH_REF)  { printf("No speech found in the reference.\n"); return 2; }
    if (st != CMP_OK)             { printf("Comparison failed (%d).\n", st); return 2; }

    printf("score        : %u / 100\n", r.score);
    printf("speech       : reference %.2f s, attempt %.2f s (speed ratio %.2f)\n",
           r.ref_speech_ms / 1000.0, r.user_speech_ms / 1000.0, r.speed_ratio);
    printf("mean distance: %.1f (0.5 dB units)\n", r.mean_cost);
    printf("timeline     : ");
    for (unsigned b = 0; b < CMP_TIMELINE_BINS; b++) putchar(" .XME"[r.timeline[b] == CMP_OK_FRAME ? 1 : r.timeline[b] == CMP_SILENCE ? 0 : r.timeline[b] + 1]);
    printf("\n               (. ok  X different  M missing  E extra)\n");
    for (int k = 0; k < r.n_seg; k++)
        printf("  %d. %-9s reference %6.2f-%6.2f s | attempt %6.2f-%6.2f s | severity %u\n", k + 1,
               cmp_kind_name(r.seg[k].kind), (s_ms + r.seg[k].ref_start_ms) / 1000.0, (s_ms + r.seg[k].ref_end_ms) / 1000.0,
               r.seg[k].user_start_ms / 1000.0, r.seg[k].user_end_ms / 1000.0, r.seg[k].severity);
    if (!r.n_seg) printf("  no incorrect parts found\n");
    return 0;
}

static void usage(void)
{
    puts("abtool - Audio Buddy algorithms on the PC\n"
         "  abtool info     <file>\n"
         "  abtool decode   <in> <out.wav>\n"
         "  abtool stretch  <in> <out.wav> <speed 0.5..2.0>\n"
         "  abtool phrases  <in>\n"
         "  abtool compare  <reference> <attempt> [sensitivity=1.0] [ref_start_ms ref_end_ms]");
}

int main(int argc, char **argv)
{
    feat_global_init();
    if (argc >= 3 && !strcmp(argv[1], "info"))    return cmd_info(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "decode"))  return cmd_decode(argv[2], argv[3]);
    if (argc >= 5 && !strcmp(argv[1], "stretch")) return cmd_stretch(argv[2], argv[3], (float)atof(argv[4]));
    if (argc >= 3 && !strcmp(argv[1], "phrases")) return cmd_phrases(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "compare"))
        return cmd_compare(argv[2], argv[3], argc >= 5 ? (float)atof(argv[4]) : 1.0f,
                           argc >= 7 ? (uint32_t)atoi(argv[5]) : 0u, argc >= 7 ? (uint32_t)atoi(argv[6]) : 0u);
    usage();
    return 1;
}
