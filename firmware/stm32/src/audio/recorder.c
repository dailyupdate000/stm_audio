/* recorder.c -- see recorder.h
 * recorder.c —— 参见 recorder.h */
/*
 * Microphone recorder: drains the engine's mic FIFO (filled by the I2S RX
 * DMA interrupt, see audio_engine.c i2s_rx_data) from the MAIN LOOP and
 *   - measures the level in 20 ms blocks (level meter + speech detection),
 *   - optionally feeds a feature stream (practice: log-mel + pitch, 16 kHz),
 *   - optionally writes a mono 16-bit WAV file to the SD card.
 * 麦克风录音（recorder）：在主循环中取出引擎的麦克风 FIFO 中的数据（由 I2S RX DMA 中断
 * 填充，见 audio_engine.c i2s_rx_data），并且
 *   - 以 20 ms 块测量电平（电平表 + 语音检测），
 *   - 可选地送入特征流（练习：log-mel + 音高，16 kHz），
 *   - 可选地把单声道 16 位 WAV 文件写入 SD 卡。
 * The sample rate is whatever the engine runs at (engine_out_rate()); for
 * practice the app switches the engine to voice mode (16 kHz) first.
 * 采样率就是引擎当前的运行速率（engine_out_rate()）；练习时应用会先把引擎切到
 * 语音模式（16 kHz）。
 *
 * State machine (rec_state_t):
 *   REC_IDLE -> rec_start -> REC_WAITING --(100 ms of loud blocks)--> REC_SPEECH
 *   WAITING/SPEECH -> rec_stop (manual, max_ms, auto-stop) -> REC_DONE
 * Auto-stop (practice): in SPEECH, after >= 300 ms of speech in total and
 * silence_ms of continuous quiet; in WAITING, after 8 s without speech.
 * 状态机（rec_state_t）：REC_IDLE -> rec_start -> REC_WAITING --（响亮块持续 100 ms）--> REC_SPEECH；
 * WAITING/SPEECH -> rec_stop（手动、max_ms、自动停止）-> REC_DONE。
 * 自动停止（练习）：在 SPEECH 状态下，语音总时长 >= 300 ms
 * 且连续安静达 silence_ms 时停止；在 WAITING 状态下，8 s 无语音后停止。
 *
 * SD writes: samples are collected in s_buf and written in 4 KB pieces
 * (WR_SAMPLES * 2 bytes = 8 sectors). Bigger pieces mean fewer, longer
 * main-loop stalls; the mic FIFO (512 ms at 16 kHz) absorbs a slow write.
 * SD 写入：样本先收集在 s_buf 中，以 4 KB 为一块写入（WR_SAMPLES * 2 字节 = 8 个扇区）。
 * 块越大，主循环停顿的次数越少但每次越长；麦克风 FIFO（16 kHz 下 512 ms）可吸收一次慢写。
 *
 * HINT: "mic overruns" in the stop log (or the console `status`) mean the
 *       main loop did not call rec_process() often enough: a slow SD card, or
 *       another long step. Try a faster card first.
 * HINT: auto-stop too early (cuts the user off in a pause) -> raise the
 *       silence_ms passed by the caller (setting end_silence_ms); never stops
 *       in a noisy room -> the +12 dB margin in analyse() may be too high for
 *       that mic; log s_noise_db and s_level_db to see.
 * 提示：停止日志（或控制台 `status`）中出现 "mic overruns"，说明主循环调用 rec_process()
 *       不够频繁：SD 卡慢，或有其他耗时步骤。先试一张更快的卡。
 * 提示：自动停止过早（在停顿处把用户截断）-> 增大调用者传入的 silence_ms
 *       （设置 end_silence_ms）；在嘈杂房间里始终不停 -> analyse() 中 +12 dB 的余量
 *       对该麦克风可能过高；记录 s_noise_db 和 s_level_db 来查看。
 */
#include "recorder.h"
#include "audio_engine.h"
#include "afile.h"
#include "wav.h"
#include "systime.h"
#include "debug.h"
#include <math.h>
#include <string.h>

#define WR_SAMPLES 2048u                       /* write to SD in 4 KB pieces / 以 4 KB 为块写入 SD */

/* All state is main-loop only; the ISR side is the engine's mic FIFO.
 * s_samples: mono samples taken from the FIFO (the recording length).
 * s_speech_ms: total loud time (not reset by pauses); s_quiet_ms: quiet time
 * since the last loud block. s_blk_acc / s_blk_n: running sum of squares and
 * sample count of the current 20 ms block. s_noise_db: noise floor tracker.
 * 所有状态仅在主循环中使用；ISR 一侧是引擎的麦克风 FIFO。
 * s_samples：从 FIFO 取出的单声道样本数（录音长度）。
 * s_speech_ms：响亮时间总和（停顿不清零）；s_quiet_ms：自上一个响亮块以来的安静时间。
 * s_blk_acc / s_blk_n：当前 20 ms 块的平方和累加值与样本数。s_noise_db：噪声底跟踪值。 */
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
 * card still leaves a valid, shorter file and no open FatFs handle.
 * 结束 WAV（用迄今已写入的大小修补文件头）并关闭文件。正常停止和写入出错后都会调用，
 * 因此即使卡出故障，也会留下一个有效但较短的文件，并且不会留下打开的 FatFs 句柄。 */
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
 * 开始录音（会先停止正在进行的录音）。path 为 NULL = 不写文件（只要特征）；fs 为 NULL =
 * 不要特征。max_ms 为 0 = 不限时。
 * 返回 0；若给了 `path` 但无法创建 WAV 文件（卡满、写保护、文件夹不存在）则返回 -1。
 * 即便如此录音仍会进行（电平表、自动停止、特征），只是没有文件，因此练习仍可用；
 * 是否告知用户由调用者决定。
 * 调用之前先切换引擎速率（语音模式）：采样率在这里被锁定。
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
            if (opened) afile_close(&s_file);       /* header write failed: do not leak the handle / 文件头写入失败：不要泄漏句柄 */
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
 * 在 20 ms 块上做电平与语音检测。
 *   电平 dB = 10 log10(mean(x^2))，x 缩放到 -1..1，所以 0 dBFS = 满幅方波，
 *   满幅正弦约为 -3 dBFS；1e-10 把下限钳在 -100。
 *   噪声底：遇到更安静的块时快速跟随（每块走 20 % 的距离），并缓慢上升
 *   （每块 +0.02 dB = +1 dB/s），因此语音不会把它抬高，但几秒内就能学会更吵的房间。
 *   "响亮" = 高于噪声底 12 dB 且高于 -50 dBFS（对噪声底本身很低的极安静房间的绝对门限）。
 *   响亮块累计 100 ms 时 WAITING -> SPEECH。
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
 * 录音期间在主循环中调用（空闲时开销很小）。以 512 样本为一块取出麦克风 FIFO
 * （栈上 1 KB），进行分析、送入特征、为 SD 卡缓冲，然后检查停止条件。长度（rec_ms）
 * 按实际收到的样本计数，因此即使主循环迟到也是准确的。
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
                     * keeps collecting meanwhile
                     * 阻塞的 SD 写入（几 ms）；期间麦克风 FIFO 继续收集。 */
                    /* On failure: keep what was written (header patched by
                     * close_file), record on without a file.
                     * 失败时：保留已写入的内容（文件头由 close_file 修补），不带文件继续录音。 */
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
    if (s_auto && s_state == REC_WAITING && ms > 8000u) rec_stop();     /* nobody spoke / 没人说话 */
}

/*
 * Stop: mic off, flush the partial buffer, patch the WAV header sizes and
 * close the file. Samples still in the mic FIFO are not drained (at most a
 * main-loop pass worth). Safe to call when not recording.
 * 停止：关闭麦克风，写出未满的缓冲，修补 WAV 文件头的大小并关闭文件。仍在麦克风 FIFO
 * 中的样本不再取出（最多一次主循环的量）。不在录音时调用也安全。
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
