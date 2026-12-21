/* recorder.c -- see recorder.h */
/*
 * Microphone recorder: drains the engine's mic FIFO (filled by the I2S RX
 * DMA interrupt, see audio_engine.c i2s_rx_data) from the MAIN LOOP and
 *   - measures the level in 20 ms blocks (level meter + speech detection),
 *   - optionally feeds a feature stream (practice: log-mel + pitch, 16 kHz),
 *   - optionally writes a mono 16-bit WAV file to the SD card.
 * The sample rate is whatever the engine runs at (engine_out_rate()); for
 * practice the app switches the engine to voice mode (16 kHz) first.
 *
 * State machine (rec_state_t):
 *   REC_IDLE -> rec_start -> REC_WAITING --(100 ms of loud blocks)--> REC_SPEECH
 *   WAITING/SPEECH -> rec_stop (manual, max_ms, auto-stop) -> REC_DONE
 * Auto-stop (practice): in SPEECH, after >= 300 ms of speech in total and
 * silence_ms of continuous quiet; in WAITING, after 8 s without speech.
 *
 * SD writes: samples are collected in s_buf and written in 4 KB pieces
 * (WR_SAMPLES * 2 bytes = 8 sectors). Bigger pieces mean fewer, longer
 * main-loop stalls; the mic FIFO (512 ms at 16 kHz) absorbs a slow write.
 *
 * HINT: "mic overruns" in the stop log (or the console `status`) mean the
 *       main loop did not call rec_process() often enough: a slow SD card, or
 *       another long step. Try a faster card first.
 * HINT: auto-stop too early (cuts the user off in a pause) -> raise the
 *       silence_ms passed by the caller (setting end_silence_ms); never stops
 *       in a noisy room -> the +12 dB margin in analyse() may be too high for
 *       that mic; log s_noise_db and s_level_db to see.
 */
#include "recorder.h"
#include "audio_engine.h"
#include "afile.h"
#include "wav.h"
#include "systime.h"
#include "debug.h"
#include <math.h>
#include <string.h>

#define WR_SAMPLES 2048u                       /* write to SD in 4 KB pieces */

/* All state is main-loop only; the ISR side is the engine's mic FIFO.
 * s_samples: mono samples taken from the FIFO (the recording length).
 * s_speech_ms: total loud time (not reset by pauses); s_quiet_ms: quiet time
 * since the last loud block. s_blk_acc / s_blk_n: running sum of squares and
 * sample count of the current 20 ms block. s_noise_db: noise floor tracker. */
static rec_state_t   s_state;
static int           s_auto, s_has_file;
static afile_t       s_file;
static wav_writer_t  s_wav;
static feat_stream_t *s_fs;
static int16_t       s_buf[WR_SAMPLES];
static uint32_t      s_buf_n;
static uint32_t      s_samples, s_rate, s_max_ms, s_silence_ms;
static uint32_t      s_speech_ms, s_quiet_ms, s_blk_n;
static float         s_blk_acc, s_noise_db = -60.0f;
static int           s_level_db = -90;
static char          s_path[96];

/* Finish the WAV (patch the header sizes with what was written so far) and
 * close it. Used at the normal stop and after a write error, so a failing
 * card still leaves a valid, shorter file and no open FatFs handle. */
static void close_file(void)
{
    if (!s_has_file) return;
    wav_write_end(&s_wav);
    afile_close(&s_file);
    s_has_file = 0;
}

/*
 * Start a recording (stopping any running one). path NULL = no file (features
 * only); fs NULL = no features. max_ms 0 = no limit.
 * Returns 0, or -1 when `path` was given but the WAV file could not be
 * created (card full, write protected, missing folder). Even then the
 * recording runs (level meter, auto-stop, features), just without a file, so
 * practice still works; the caller decides whether to tell the user.
 * Switch the engine rate (voice mode) BEFORE calling: the rate is latched here.
 */
int rec_start(const char *path, feat_stream_t *fs, uint32_t max_ms, uint32_t silence_ms, int auto_stop)
{
    rec_stop();
    s_rate = engine_out_rate();
    s_fs = fs;
    s_auto = auto_stop;
    s_max_ms = max_ms;
    s_silence_ms = silence_ms;
    s_samples = s_buf_n = s_speech_ms = s_quiet_ms = s_blk_n = 0;
    s_blk_acc = 0.0f;
    s_noise_db = -60.0f;
    s_has_file = 0;
    s_path[0] = 0;
    int rc = 0;
    if (path) {
        int opened = afile_open(&s_file, path, AFILE_WRITE) == 0;
        if (opened && wav_write_begin(&s_wav, &s_file, s_rate, 1) == 0) {
            s_has_file = 1;
            strncpy(s_path, path, sizeof s_path - 1u);
        } else {
            if (opened) afile_close(&s_file);       /* header write failed: do not leak the handle */
            rc = -1;
            LOGE("rec", "cannot create %s (card full / write protected?)", path);
        }
    }
    if (s_fs && s_rate != FEAT_FS) LOGE("rec", "features need %u Hz, engine runs %u Hz", FEAT_FS, s_rate);
    engine_mic_enable(1);
    s_state = REC_WAITING;
    LOGI("rec", "start %s @%u Hz", path ? path : "(memory)", s_rate);
    return rc;
}

/*
 * Level and speech detection on 20 ms blocks.
 *   level dB = 10 log10(mean(x^2)), x scaled to -1..1, so 0 dBFS = full-scale
 *   square wave, about -3 dBFS for a full-scale sine; 1e-10 floors it at -100.
 *   Noise floor: follows quieter blocks quickly (20 % of the way per block)
 *   and creeps up slowly (+0.02 dB per block = +1 dB/s), so speech does not
 *   pull it up but a noisier room is learned within seconds.
 *   "Loud" = 12 dB above the floor AND above -50 dBFS (absolute gate for very
 *   quiet rooms, where the floor itself is low).
 *   100 ms of loud blocks in total switch WAITING -> SPEECH.
 */
static void analyse(const int16_t *x, uint32_t n)
{
    uint32_t blk = s_rate / 50u;                            /* 20 ms */
    for (uint32_t i = 0; i < n; i++) {
        float v = (float)x[i] * (1.0f / 32768.0f);
        s_blk_acc += v * v;
        if (++s_blk_n < blk) continue;
        float db = 10.0f * log10f(s_blk_acc / (float)blk + 1e-10f);
        s_level_db = (int)db;
        s_blk_acc = 0.0f;
        s_blk_n = 0;
        if (db < s_noise_db) s_noise_db = 0.8f * s_noise_db + 0.2f * db; else s_noise_db += 0.02f;
        int loud = db > s_noise_db + 12.0f && db > -50.0f;
        if (loud) { s_speech_ms += 20u; s_quiet_ms = 0; if (s_speech_ms >= 100u) s_state = REC_SPEECH; }
        else      { s_quiet_ms += 20u; }
    }
}

/*
 * Call from the main loop while recording (cheap when idle). Drains the mic
 * FIFO in 512-sample pieces (1 KB on the stack), analyses, feeds features,
 * buffers for the SD card, then checks the stop conditions. The length
 * (rec_ms) counts samples actually received, so it is exact even if the
 * main loop was late.
 */
void rec_process(void)
{
    if (s_state != REC_WAITING && s_state != REC_SPEECH) return;
    int16_t tmp[512];
    uint32_t n;
    while ((n = engine_mic_read(tmp, 512)) > 0) {
        analyse(tmp, n);
        if (s_fs) feat_push(s_fs, tmp, n);
        if (s_has_file) {
            for (uint32_t i = 0; i < n; i++) {
                s_buf[s_buf_n++] = tmp[i];
                if (s_buf_n == WR_SAMPLES) {
                    /* the blocking SD write (several ms); the mic FIFO
                     * keeps collecting meanwhile */
                    /* On failure: keep what was written (header patched by
                     * close_file), record on without a file. */
                    int err = wav_write(&s_wav, s_buf, s_buf_n);
                    s_buf_n = 0;
                    if (err) { LOGE("rec", "SD write failed"); close_file(); break; }
                }
            }
        }
        s_samples += n;
    }
    uint32_t ms = rec_ms();
    if (s_max_ms && ms >= s_max_ms) { rec_stop(); return; }
    if (s_auto && s_state == REC_SPEECH && s_speech_ms >= 300u && s_quiet_ms >= s_silence_ms) rec_stop();
    if (s_auto && s_state == REC_WAITING && ms > 8000u) rec_stop();     /* nobody spoke */
}

/*
 * Stop: mic off, flush the partial buffer, patch the WAV header sizes and
 * close the file. Samples still in the mic FIFO are not drained (at most a
 * main-loop pass worth). Safe to call when not recording.
 */
void rec_stop(void)
{
    if (s_state != REC_WAITING && s_state != REC_SPEECH) return;
    engine_mic_enable(0);
    if (s_has_file && s_buf_n) wav_write(&s_wav, s_buf, s_buf_n);
    s_buf_n = 0;
    close_file();
    s_state = REC_DONE;
    LOGI("rec", "stop: %u ms, speech %u ms, overruns %u", rec_ms(), s_speech_ms, engine_mic_overruns());
}

rec_state_t rec_state(void)   { return s_state; }
int         rec_active(void)  { return s_state == REC_WAITING || s_state == REC_SPEECH; }
uint32_t    rec_ms(void)      { return s_rate ? (uint32_t)((uint64_t)s_samples * 1000u / s_rate) : 0u; }
int         rec_level_db(void){ return s_level_db; }
const char *rec_path(void)    { return s_path; }
