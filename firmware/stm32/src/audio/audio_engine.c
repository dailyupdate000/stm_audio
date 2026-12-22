/* audio_engine.c -- see audio_engine.h */
/* audio_engine.c —— 见 audio_engine.h */
/*
 * The playback / capture pipeline, i.e. the "heart" of the device.
 * 播放 / 采集流水线，也就是设备的“心脏”。
 *
 * Data flow (playback), all in the MAIN LOOP via engine_process() -> pump():
 *
 *   source_read()   file rate, 1-2 ch, int16          -> s_in    (IN_FRAMES)
 *   rs_process()    resample to the engine rate        -> s_stage (STAGE_FRAMES)
 *   taps            mono mix -> phrase tracker, ref features (voice mode only)
 *   mono -> stereo  in place, so everything after this point is stereo
 *   ts_push/pull    WSOLA time-stretch (speed)         -> s_tmp   (CHUNK)
 *   gain            10 ms fade in/out + volume (float)
 *   rb_write()      output FIFO s_out (OUT_FIFO stereo frames)
 *
 * 数据流（播放），全部在主循环中通过 engine_process() -> pump() 完成：
 * source_read() 以文件采样率读取 1-2 声道 int16 数据到 s_in（IN_FRAMES）；
 * rs_process() 重采样到引擎采样率，存入 s_stage（STAGE_FRAMES）；
 * 分接（taps）把混合后的单声道送给语句跟踪器和参考特征（仅语音模式）；
 * 原地将单声道扩展为立体声，此后的所有数据都是立体声；
 * ts_push/pull 做 WSOLA 变速不变调（速度），输出到 s_tmp（CHUNK）；
 * 增益阶段做 10 ms 淡入/淡出 + 音量（浮点）；
 * rb_write() 写入输出 FIFO s_out（OUT_FIFO 个立体声帧）。
 *
 * and then in the DMA INTERRUPT (i2s_tx_fill, called per half-buffer):
 *
 *   rb_read()       FIFO -> DMA half-buffer (or silence on underrun)
 *   up3_run()       only on Bluetooth + 16 kHz engine: 16 -> 48 kHz (rate3.c)
 *   beep mix        UI beep, generated at the I2S rate
 *
 * 然后在 DMA 中断中（i2s_tx_fill，每半个缓冲区调用一次）：
 * rb_read() 把 FIFO 数据读到 DMA 半缓冲区（欠载时输出静音）；
 * up3_run() 仅在蓝牙 + 16 kHz 引擎时使用：16 -> 48 kHz（rate3.c）；
 * 提示音混音：UI 提示音，以 I2S 采样率生成。
 *
 * Capture: i2s_rx_data (DMA interrupt) takes the left slot (or down3 for
 * Bluetooth 48 -> 16 kHz) and writes mono samples to the mic FIFO s_mic;
 * the recorder (recorder.c) reads it from the main loop.
 * 采集：i2s_rx_data（DMA 中断）取左声道时隙（蓝牙时用 down3 做 48 -> 16 kHz），
 * 把单声道样本写入麦克风 FIFO s_mic；录音模块（recorder.c）在主循环中读取它。
 *
 * Contexts and sharing:
 *   - s_out / s_mic are SPSC ring buffers (ringbuf.h): one side is the ISR,
 *     the other the main loop, so they need no lock for normal read/write.
 *     rb_clear() moves the consumer index from the "wrong" side, which is why
 *     it is wrapped in __disable_irq() when called from the main loop.
 *   - s_state is read by the ISR: only ENG_PLAYING drains the output FIFO.
 *   - s_x3, s_up3, s_down3 are changed only with interrupts disabled.
 *   - Everything under "main-loop state" must never be touched by an ISR.
 * 执行上下文与共享：
 *   - s_out / s_mic 是 SPSC（单生产者单消费者）环形缓冲区（ringbuf.h）：一端是 ISR，
 *     另一端是主循环，因此正常读写无需加锁。rb_clear() 从“错误”的一端移动
 *     消费者索引，所以在主循环中调用时要用 __disable_irq() 包起来。
 *   - s_state 由 ISR 读取：只有 ENG_PLAYING 状态才会消耗输出 FIFO。
 *   - s_x3、s_up3、s_down3 只在关中断时修改。
 *   - “main-loop state”（主循环状态）下的所有变量绝不能被 ISR 访问。
 *
 * Buffer sizing:
 *   - OUT_FIFO is the latency/robustness trade-off: the longest a main-loop
 *     step may block without an audible dropout (see docs/architecture.md
 *     section 3: 2048 frames = 46 ms at 44.1 kHz, 43 ms at 48 kHz).
 *   - MIC_FIFO is larger (512 ms at 16 kHz) because the recorder's SD writes
 *     can stall for a long time while the card allocates clusters.
 *   - Both are powers of two (ringbuf.h requirement).
 * 缓冲区大小：
 *   - OUT_FIFO 是延迟与稳健性之间的折中：它决定了主循环的某一步最多能阻塞多久
 *     而不产生可闻的断音（见 docs/architecture.md 第 3 节：2048 帧在 44.1 kHz
 *     下为 46 ms，在 48 kHz 下为 43 ms）。
 *   - MIC_FIFO 更大（16 kHz 下 512 ms），因为 SD 卡分配簇时，
 *     录音模块的 SD 写入可能会长时间停顿。
 *   - 两者都是 2 的幂（ringbuf.h 的要求）。
 *
 * Rate selection (choose_rate / choose_i2s_rate): see the table in
 * audio_engine.h and docs/architecture.md section 4.
 * 采样率选择（choose_rate / choose_i2s_rate）：见 audio_engine.h 中的表格
 * 以及 docs/architecture.md 第 4 节。
 *
 * HINT: the console `status` command prints the underrun and mic-overrun
 *       counters. Rising underruns while playing = some main-loop step blocks
 *       longer than the output FIFO lasts (OLED, SD, a long compare_run...).
 *       Find it before enlarging OUT_FIFO: RAM is almost full (~4 KB free).
 *       Intentional gaps (refilling after a seek/resume, draining the fade
 *       at pause, end of file) are not counted, so every count is real.
 * 提示：控制台 `status` 命令会打印欠载（underrun）和麦克风溢出（overrun）计数。
 *       播放时欠载计数不断增加 = 主循环中某一步的阻塞时间超过了输出 FIFO
 *       能支撑的时长（OLED、SD、耗时较长的 compare_run……）。
 *       先找到它，再考虑加大 OUT_FIFO：RAM 几乎已满（约 4 KB 空闲）。
 *       有意产生的间隙（跳转/恢复后的重新填充、暂停时排空淡出、文件结束）
 *       不计入，因此每一次计数都是真实的欠载。
 */
#include "audio_engine.h"
#include "source.h"
#include "resampler.h"
#include "timestretch.h"
#include "rate3.h"
#include "ringbuf.h"
#include "vad.h"
#include "i2s_audio.h"
#include "clock.h"
#include "wm8960.h"
#include "debug.h"
#include "bt_module.h"
#include <math.h>
#include <string.h>

/* Sizes. Units matter: a "frame" is one sample per channel (a stereo frame is
 * two int16), a "sample" is one int16 value.
 * 大小定义。注意单位：“帧”是每个声道各一个样本（一个立体声帧是两个 int16），
 * “样本”是一个 int16 值。 */
#define CHUNK        256u               /* frames per pump step                / 每个 pump 步骤的帧数 */
#define OUT_FIFO     2048u              /* stereo frames (46 ms at 44.1 kHz)   / 立体声帧（44.1 kHz 下 46 ms） */
#define MIC_FIFO     8192u              /* mono samples (512 ms at 16 kHz): rides out SD write stalls / 单声道样本（16 kHz 下 512 ms）：可扛过 SD 写入停顿 */
/* IN_FRAMES: frames per source_read() (decoder output, file rate).
 * STAGE_FRAMES: resampler output capacity per fill_stage(). When upsampling,
 * 512 input frames can need more than 1024 outputs (22.05 -> 48 kHz: ~1115);
 * rs_process() then stops at the cap and the rest of s_in is used next time.
 * IN_FRAMES：每次 source_read() 的帧数（解码器输出，文件采样率）。
 * STAGE_FRAMES：每次 fill_stage() 的重采样器输出容量。升采样时，512 个输入帧
 * 可能需要超过 1024 个输出帧（22.05 -> 48 kHz：约 1115）；此时 rs_process()
 * 在达到上限时停止，s_in 中剩余的数据留到下次使用。 */
#define IN_FRAMES    512u
#define STAGE_FRAMES 1024u
/* Phrase starts remembered per file (PREV/NEXT sentence, practice). */
/* 每个文件记住的语句起点数量（用于上一句/下一句、练习）。 */
#define MAX_PHRASES  256u

/* ---- state shared with the DMA interrupts ---- */
/* ---- 与 DMA 中断共享的状态 ---- */
/* s_out_mem: OUT_FIFO stereo frames = 4096 int16 = 8 KB of SRAM. */
/* s_out_mem：OUT_FIFO 个立体声帧 = 4096 个 int16 = 8 KB SRAM。 */
static int16_t           s_out_mem[OUT_FIFO * 2u];
static ringbuf_t         s_out;
/* s_mic_mem: 8192 mono int16 = 16 KB of SRAM. */
/* s_mic_mem：8192 个单声道 int16 = 16 KB SRAM。 */
static int16_t           s_mic_mem[MIC_FIFO];
static ringbuf_t         s_mic;
/* Which I2S port is "live" (ROUTE_WIRED = I2S2 codec, ROUTE_BT = I2S3 module).
 * The other port keeps running but gets silence and its RX data is ignored.
 * 当前“有效”的 I2S 端口（ROUTE_WIRED = I2S2 编解码器，ROUTE_BT = I2S3 模块）。
 * 另一个端口继续运行，但只输出静音，其 RX 数据被忽略。 */
static volatile int      s_route = ROUTE_WIRED;
static volatile int      s_mic_on;
static volatile uint32_t s_underruns, s_mic_overruns;
/* UI beep: a 32-bit phase accumulator walking a 256-entry sine table.
 * s_beep_left counts I2S frames still to play.
 * UI 提示音：用一个 32 位相位累加器遍历 256 项正弦表。
 * s_beep_left 记录还需播放的 I2S 帧数。 */
static volatile uint32_t s_beep_left, s_beep_phase, s_beep_inc;
static int16_t           s_sine[256];
/* x3: the engine runs at 16 kHz but I2S3 (Bluetooth module) at 48 kHz,
 * converted here in the interrupt (rate3.h). Set only with the IRQs off.
 * x3：引擎运行在 16 kHz，而 I2S3（蓝牙模块）运行在 48 kHz，
 * 在这里的中断中完成转换（rate3.h）。只在关中断时设置。 */
static volatile int      s_x3;
static up3_t             s_up3;
static down3_t           s_down3;
/* Underrun bookkeeping between the main loop and the TX ISR:
 * s_refilling: the FIFO was emptied on purpose (flush on seek/open/rate
 *   change) or play just resumed on an empty FIFO. Set by the main loop,
 *   cleared by the ISR at its first COMPLETE read, i.e. once audio flows
 *   again; from then on a short read is a real underrun. (Clearing it in
 *   the ISR rather than in pump() means a pipeline too slow to ever fill the
 *   FIFO is still counted.)
 * s_draining: the fade-out at pause / stop-at has been written; the ISR keeps
 *   playing the FIFO until it is empty, then the main loop sets ENG_PAUSED.
 *   The FIFO running dry is the expected end, not an underrun.
 * 主循环与 TX ISR 之间的欠载记账：
 * s_refilling：FIFO 被有意清空（跳转/打开/采样率变化时的冲刷），或者刚在空 FIFO
 *   上恢复播放。由主循环置位，由 ISR 在第一次完整读取时清除，即音频重新流动时；
 *   此后读取不足才算真正的欠载。（在 ISR 而不是 pump() 中清除，意味着
 *   一条慢到永远填不满 FIFO 的流水线仍会被计入。）
 * s_draining：暂停 / stop-at 的淡出已写入；ISR 继续播放 FIFO 直到其为空，
 *   然后主循环设置 ENG_PAUSED。此时 FIFO 耗尽是预期的结束，而不是欠载。 */
static volatile int      s_refilling, s_draining;

/* ---- main-loop state ---- */
/* ---- 主循环状态 ---- */
/* s_src: open file + its decoder (WAV or MP3). s_rs: file rate -> engine rate.
 * s_ts: WSOLA time-stretch, ~26 KB; its input ring doubles as the DTW scratch
 * (engine_scratch). s_pt: live pause detector that builds the phrase list.
 * s_src：已打开的文件及其解码器（WAV 或 MP3）。s_rs：文件采样率 -> 引擎采样率。
 * s_ts：WSOLA 变速不变调，约 26 KB；其输入环形缓冲区兼作 DTW 临时工作区
 * （engine_scratch）。s_pt：实时停顿检测器，用于建立语句列表。 */
static source_t    s_src;
static int         s_open;
static char        s_path[128];
static resampler_t s_rs;
static ts_t        s_ts;
static phrase_tracker_t s_pt;

/* s_in: decoded file frames (s_src.ch channels), s_in_pos = next unused frame.
 * s_stage: resampled frames, ALWAYS stereo after fill_stage(); s_stage_pos =
 * next frame not yet accepted by ts_push(). s_mono: mono copy for the taps.
 * s_tmp: one CHUNK of time-stretched stereo output before gain.
 * s_in：解码后的文件帧（s_src.ch 个声道），s_in_pos = 下一个未使用的帧。
 * s_stage：重采样后的帧，fill_stage() 之后总是立体声；s_stage_pos =
 * 下一个尚未被 ts_push() 接收的帧。s_mono：供分接使用的单声道副本。
 * s_tmp：一个 CHUNK 的变速后立体声输出（增益处理前）。 */
static int16_t  s_in[IN_FRAMES * 2u];
static uint32_t s_in_n, s_in_pos;
static int16_t  s_stage[STAGE_FRAMES * 2u];
static uint32_t s_stage_n, s_stage_pos;
static int16_t  s_mono[STAGE_FRAMES];
static int16_t  s_tmp[CHUNK * 2u];

/* s_state is volatile because i2s_tx_fill() reads it in the ISR.
 * s_pausing: a fade-out is in progress; ENG_PAUSED is set when the gain hits 0.
 * s_eof: the source returned no more frames; the stretcher is being flushed.
 * s_gain: fade gain 0..1, moved by s_gain_step per frame (10 ms ramp).
 * s_vol_gain: digital volume, 1.0 on the wired route (the codec does volume).
 * s_rate: engine rate in Hz; 0 forces reconfigure() to redo everything.
 * Playback position = s_base_ms (where the last seek landed) + the
 * time-stretch read position converted to ms (engine_pos_ms).
 * s_phr[]: phrase start times (ms), kept sorted, filled while the file plays.
 * s_tap: practice only, reference features of what is played.
 * s_scratch_lent: s_ts.buf is lent out (engine_scratch), rebuild before play.
 * s_state 是 volatile，因为 i2s_tx_fill() 在 ISR 中读取它。
 * s_pausing：正在淡出；增益降到 0 时设置 ENG_PAUSED。
 * s_eof：数据源已没有更多帧；正在冲刷变速器。
 * s_gain：淡入淡出增益 0..1，每帧变化 s_gain_step（10 ms 斜坡）。
 * s_vol_gain：数字音量，有线路由时为 1.0（由编解码器调节音量）。
 * s_rate：引擎采样率（Hz）；为 0 时强制 reconfigure() 全部重做。
 * 播放位置 = s_base_ms（上次跳转到达的位置）+ 换算成 ms 的变速读取位置
 * （engine_pos_ms）。
 * s_phr[]：语句起始时间（ms），保持有序，在文件播放过程中填充。
 * s_tap：仅用于练习，记录所播放内容的参考特征。
 * s_scratch_lent：s_ts.buf 已被借出（engine_scratch），播放前需要重建。 */
static volatile eng_state_t s_state;
static int      s_pausing, s_eof;
static float    s_gain, s_gain_step, s_vol_gain = 1.0f;
static uint32_t s_volume = 60;
static float    s_speed = 1.0f;
static uint32_t s_rate;
static int      s_voice;
static uint32_t s_base_ms;
static uint32_t s_loop_a, s_loop_b, s_stop_at;
static uint32_t s_phr[MAX_PHRASES], s_nphr;
static phrase_ev_t s_ph_ev;
static uint32_t s_ph_ev_ms;
static feat_stream_t *s_tap;
static int      s_scratch_lent;

/* =================== interrupt side ===================================== */
/* =================== 中断侧 ============================================= */

/*
 * Called by the I2S driver from the TX DMA interrupt (half / full transfer)
 * for EACH running port: fill `frames` stereo frames at the I2S rate into
 * dst. Must be short (a few us): only copying, the x3 filter and the beep.
 * 由 I2S 驱动在 TX DMA 中断（半传输 / 全传输）中为每个运行中的端口调用：
 * 以 I2S 采样率向 dst 填充 `frames` 个立体声帧。必须很短（几 us）：
 * 只做复制、x3 滤波和提示音。
 *
 * - Not the active route -> silence.
 * - Not ENG_PLAYING -> silence (the FIFO is left untouched; it is empty
 *   anyway after a pause, see the drain note above pump()).
 * - FIFO short -> the rest is zero-filled and counted as an underrun, except
 *   where running dry is expected: end of file (s_eof), refilling after a
 *   flush or resume (s_refilling), draining the pause fade (s_draining).
 * - 不是当前路由 -> 静音。
 * - 不是 ENG_PLAYING -> 静音（FIFO 不动；暂停后它本来就是空的，
 *   见 pump() 上方关于排空的说明）。
 * - FIFO 数据不足 -> 其余部分补零并计为一次欠载，但预期会耗尽的情况除外：
 *   文件结束（s_eof）、冲刷或恢复后的重新填充（s_refilling）、
 *   排空暂停淡出（s_draining）。
 */
void i2s_tx_fill(i2s_port_t port, int16_t *dst, uint32_t frames)
{
    uint32_t n = frames * 2u, got = 0;
    if ((int)port == s_route) {
        if (s_x3) {
            /* 16 kHz engine -> 48 kHz module: read a third, interpolate x3 */
            /* 16 kHz 引擎 -> 48 kHz 模块：读取三分之一的帧，再做 x3 插值 */
            /* I2S_HALF_FRAMES (240) is a multiple of 3, so frames/3 is exact:
             * 80 engine frames in, 240 I2S frames out. `lo` is on the ISR
             * stack (320 bytes). up3 keeps its filter history between calls,
             * so consecutive half-buffers join without a seam.
             * I2S_HALF_FRAMES（240）是 3 的倍数，因此 frames/3 是精确的：
             * 输入 80 个引擎帧，输出 240 个 I2S 帧。`lo` 位于 ISR 栈上（320 字节）。
             * up3 在多次调用之间保留滤波器历史，因此相邻的半缓冲区无缝衔接。 */
            int16_t lo[(I2S_HALF_FRAMES / 3u) * 2u];
            uint32_t m = (frames / 3u) * 2u;
            if (s_state == ENG_PLAYING) {
                got = rb_read(&s_out, lo, m);
                if (got < m && !s_eof && !s_refilling && !s_draining) s_underruns++;
                if (got == m) s_refilling = 0;              /* audio flows again / 音频重新流动 */
            }
            if (got < m) memset(lo + got, 0, (m - got) * sizeof(int16_t));
            up3_run(&s_up3, lo, frames / 3u, dst);
        } else {
            if (s_state == ENG_PLAYING) {
                got = rb_read(&s_out, dst, n);
                if (got < n && !s_eof && !s_refilling && !s_draining) s_underruns++;
                if (got == n) s_refilling = 0;              /* audio flows again / 音频重新流动 */
            }
            if (got < n) memset(dst + got, 0, (n - got) * sizeof(int16_t));
        }
        /* Beep: the top 8 bits of the 32-bit phase index the sine table, so
         * s_beep_inc = hz * 2^32 / fs (see engine_beep). Music is halved
         * (-6 dB) under the beep so the sum rarely clips; ab_sat16 catches
         * the rest.
         * 提示音：32 位相位的最高 8 位作为正弦表索引，因此
         * s_beep_inc = hz * 2^32 / fs（见 engine_beep）。提示音期间音乐减半
         * （-6 dB），使叠加结果很少削波；剩余情况由 ab_sat16 兜底。 */
        for (uint32_t i = 0; s_beep_left && i < frames; i++, s_beep_left--) {
            int32_t b = s_sine[(s_beep_phase >> 24) & 0xFFu];
            s_beep_phase += s_beep_inc;
            dst[2u * i]      = ab_sat16(dst[2u * i] / 2 + b);
            dst[2u * i + 1u] = ab_sat16(dst[2u * i + 1u] / 2 + b);
        }
    } else {
        memset(dst, 0, n * sizeof(int16_t));
    }
}

/*
 * Called from the RX DMA interrupt with `frames` stereo frames captured at
 * the I2S rate. Pushes MONO samples at the engine rate into the mic FIFO.
 * The mic is in the left slot on both routes (codec ADC left / module HFP).
 * A full FIFO (recorder not keeping up) drops samples and counts an overrun.
 * 在 RX DMA 中断中调用，传入以 I2S 采样率采集的 `frames` 个立体声帧。
 * 以引擎采样率把单声道样本推入麦克风 FIFO。两种路由下麦克风都在左声道时隙
 * （编解码器 ADC 左声道 / 模块 HFP）。FIFO 满时（录音跟不上）丢弃样本并计一次溢出。
 */
void i2s_rx_data(i2s_port_t port, const int16_t *src, uint32_t frames)
{
    if (!s_mic_on || (int)port != s_route) return;
    /* ISR stack buffer (480 bytes); the clamp below protects it. */
    /* ISR 栈上的缓冲区（480 字节）；下面的限幅保护它不越界。 */
    int16_t mono[I2S_HALF_FRAMES];
    if (frames > I2S_HALF_FRAMES) frames = I2S_HALF_FRAMES;
    uint32_t n;
    if (s_x3) {
        n = down3_run(&s_down3, src, frames, mono);          /* 48 kHz module -> 16 kHz / 48 kHz 模块 -> 16 kHz */
    } else {
        for (uint32_t i = 0; i < frames; i++) mono[i] = src[2u * i];   /* left slot / 左声道时隙 */
        n = frames;
    }
    if (rb_write(&s_mic, mono, n) < n) s_mic_overruns++;
}

/* =================== helpers ============================================ */
/* =================== 辅助函数 =========================================== */

/* Engine rate (what the pipeline, recorder and features run at). */
/* 引擎采样率（流水线、录音和特征提取所使用的采样率）。 */
/* HINT: to add a route or mode with its own rate, extend this function and
 *       choose_i2s_rate() together; reconfigure() does the rest, as long as
 *       the I2S rate is one PLLI2S can make (clock_audio_rate_supported()).
 * 提示：要新增一种有自己采样率的路由或模式，请同时扩展本函数和
 *       choose_i2s_rate()；只要该 I2S 采样率是 PLLI2S 能产生的
 *       （clock_audio_rate_supported()），其余工作由 reconfigure() 完成。 */
static uint32_t choose_rate(void)
{
    if (s_voice) return 16000u;                     /* practice: speech features at 16 kHz / 练习：语音特征使用 16 kHz */
    if (s_route == ROUTE_BT) return BT_I2S_RATE;    /* module is fixed at 48 kHz / 模块固定为 48 kHz */
    if (s_open && clock_audio_rate_supported(s_src.fs)) return s_src.fs;
    return 44100u;
}

/* I2S rate. Bluetooth: always 48 kHz (the module's fixed format); the 16 kHz
 * voice engine is converted x3 in the interrupts. Wired: the engine rate.
 * I2S 采样率。蓝牙：始终为 48 kHz（模块的固定格式）；16 kHz 的语音引擎
 * 在中断中做 x3 转换。有线：等于引擎采样率。 */
static uint32_t choose_i2s_rate(uint32_t engine_rate)
{
    return s_route == ROUTE_BT ? BT_I2S_RATE : engine_rate;
}

/*
 * Drop all buffered audio and restart the resampler and time-stretcher at
 * the current s_rate. Called on seek, open and rate change. The source
 * itself is not moved: callers seek it first. Main loop only.
 * Note ts_init() rewrites s_ts.buf, which ends any engine_scratch() loan.
 * 丢弃所有已缓冲的音频，并以当前 s_rate 重启重采样器和变速器。在跳转、
 * 打开文件和采样率变化时调用。数据源本身不移动：调用者需先对其跳转。
 * 仅限主循环。注意 ts_init() 会重写 s_ts.buf，从而结束任何 engine_scratch() 借用。
 */
static void flush_pipeline(void)
{
    /* A pause that was fading or draining completes right here (the faded
     * audio is being thrown away), so a seek during a pause does not
     * restart playback.
     * 正在淡出或排空的暂停在这里直接完成（淡出的音频将被丢弃），
     * 因此暂停期间的跳转不会重新开始播放。 */
    if ((s_pausing || s_draining) && s_state == ENG_PLAYING) s_state = ENG_PAUSED;
    s_pausing = 0;
    s_draining = 0;
    /* rb_clear() writes the consumer index, which the ISR normally owns.
     * s_refilling is set in the same IRQ-off window, so the ISR cannot see
     * the empty FIFO without the flag, nor clear the flag before the clear.
     * rb_clear() 会写消费者索引，而它通常归 ISR 所有。s_refilling 在同一个
     * 关中断窗口内置位，因此 ISR 既不会看到没有该标志的空 FIFO，
     * 也不会在清空之前就清除该标志。 */
    __disable_irq();
    rb_clear(&s_out);
    s_refilling = 1;
    __enable_irq();
    /* Fade step for the CURRENT rate: 0 -> 1 in 10 ms (s_rate frames per s).
     * Recomputed here because every rate change goes through this function.
     * 当前采样率下的淡入淡出步长：10 ms 内从 0 到 1（每秒 s_rate 帧）。
     * 在这里重新计算，因为每次采样率变化都会经过本函数。 */
    if (s_rate) s_gain_step = 1.0f / (0.010f * (float)s_rate);
    s_in_n = s_in_pos = 0;
    s_stage_n = s_stage_pos = 0;
    if (s_open) rs_init(&s_rs, s_src.fs, s_rate, s_src.ch);
    /* Always 2 channels: fill_stage() widens mono files before ts_push(). */
    /* 始终为 2 声道：fill_stage() 会在 ts_push() 之前把单声道文件扩展为立体声。 */
    ts_init(&s_ts, s_rate, 2);
    ts_set_speed(&s_ts, s_speed);
    s_eof = 0;
    s_scratch_lent = 0;
}

/* Wired: the WM8960 does the volume in hardware (keeps full sample
 * resolution). Bluetooth: no codec in the path, so scale the samples.
 * 有线：由 WM8960 在硬件中调节音量（保持完整的样本分辨率）。
 * 蓝牙：通路中没有编解码器，因此直接缩放样本。 */
static void apply_volume(void)
{
    if (s_route == ROUTE_WIRED) {
        wm8960_set_volume(s_volume);
        s_vol_gain = 1.0f;
    } else {
        float v = (float)s_volume / 100.0f;
        s_vol_gain = v * v;                         /* perceptual curve for the digital gain / 数字增益采用符合听感的曲线 */
    }
}

/*
 * Bring engine rate, I2S rate and the x3 converter in line with the current
 * route / voice mode / file. No-op if nothing changed. Otherwise it restarts
 * I2S (short silence), resets the rate3 filters and the mic FIFO with IRQs
 * off, rebuilds the pipeline and re-seeks the source to the same position.
 * Main loop only.
 * 使引擎采样率、I2S 采样率和 x3 转换器与当前路由 / 语音模式 / 文件保持一致。
 * 若没有变化则什么也不做。否则重启 I2S（短暂静音），在关中断下复位 rate3
 * 滤波器和麦克风 FIFO，重建流水线，并让数据源重新跳转到同一位置。
 * 仅限主循环。
 */
static void reconfigure(void)
{
    uint32_t rate = choose_rate();
    uint32_t i2s = choose_i2s_rate(rate);
    int x3 = i2s == 3u * rate;
    if (rate == s_rate && i2s == i2s_audio_rate() && x3 == s_x3) return;
    uint32_t pos = engine_pos_ms();
    if (i2s != i2s_audio_rate() && i2s_audio_start(i2s) != 0) { LOGE("engine", "rate %u not supported", i2s); return; }
    /* The ISR must never see a half-reset filter or a stale s_x3. */
    /* 绝不能让 ISR 看到复位了一半的滤波器或过时的 s_x3。 */
    __disable_irq();
    up3_init(&s_up3);
    down3_init(&s_down3);
    s_x3 = x3;
    rb_clear(&s_mic);
    __enable_irq();
    s_rate = rate;
    phrase_init(&s_pt, rate);
    flush_pipeline();
    if (s_open) { source_seek_ms(&s_src, pos); s_base_ms = pos; phrase_set_pos(&s_pt, (uint64_t)pos * rate / 1000u); }
    LOGI("engine", "engine %u Hz, I2S %u Hz (%s%s)", rate, i2s, s_route == ROUTE_BT ? "bluetooth" : "wired",
         s_voice ? ", voice" : "");
}

/*
 * Insert a phrase start (ms) into the sorted list s_phr[]. Starts within
 * 300 ms of a known one count as the same phrase, so playing a part twice
 * (A-B loop, seek back) adds no duplicates. When the list is full: ignored.
 * 把一个语句起点（ms）插入有序列表 s_phr[]。与已知起点相距 300 ms 以内的
 * 视为同一语句，因此重复播放某段（A-B 循环、向后跳转）不会产生重复项。
 * 列表已满时：忽略。
 */
static void add_phrase(uint32_t ms)
{
    for (uint32_t i = 0; i < s_nphr; i++)
        if ((s_phr[i] > ms ? s_phr[i] - ms : ms - s_phr[i]) < 300u) return;    /* already known / 已知 */
    if (s_nphr >= MAX_PHRASES) return;
    /* insertion-sort step: shift larger entries up by one */
    /* 插入排序的一步：把较大的项向后移一位 */
    uint32_t i = s_nphr++;
    while (i > 0 && s_phr[i - 1u] > ms) { s_phr[i] = s_phr[i - 1u]; i--; }
    s_phr[i] = ms;
}

/* =================== public API ========================================= */
/* =================== 公共 API =========================================== */

/* Call once at start-up, after the I2S driver and the codec are set up. */
/* 启动时调用一次，须在 I2S 驱动和编解码器初始化之后。 */
void engine_init(void)
{
    /* Beep table: one sine period, amplitude 6000 (about -15 dBFS). */
    /* 提示音表：一个正弦周期，幅度 6000（约 -15 dBFS）。 */
    for (int i = 0; i < 256; i++) s_sine[i] = (int16_t)(6000.0f * sinf(6.2831853f * (float)i / 256.0f));
    rb_init(&s_out, s_out_mem, OUT_FIFO * 2u);
    rb_init(&s_mic, s_mic_mem, MIC_FIFO);
    s_state = ENG_STOPPED;
    s_rate = 0;
    reconfigure();
    apply_volume();
}

/*
 * Open a file for playback. Returns 0, -1 (cannot open / unknown format) or
 * -2 (file rate above TS_MAX_FS * 4 = 192 kHz, refused). Clears the phrase
 * list and the A-B loop. The engine rate is recomputed because the wired
 * route follows the file rate.
 * 打开一个文件用于播放。返回 0、-1（无法打开 / 未知格式）或
 * -2（文件采样率高于 TS_MAX_FS * 4 = 192 kHz，拒绝）。清空语句列表和 A-B 循环。
 * 由于有线路由跟随文件采样率，会重新计算引擎采样率。
 */
int engine_open(const char *path)
{
    engine_close();
    if (source_open(&s_src, path) != 0) { LOGE("engine", "cannot open %s", path); return -1; }
    if (s_src.fs > TS_MAX_FS * 4u) { source_close(&s_src); return -2; }
    s_open = 1;
    strncpy(s_path, path, sizeof s_path - 1u);
    s_path[sizeof s_path - 1u] = 0;
    s_nphr = 0;
    s_base_ms = 0;
    s_loop_a = s_loop_b = s_stop_at = 0;
    s_rate = 0;                                      /* force: file rate may differ / 强制重配：文件采样率可能不同 */
    reconfigure();
    flush_pipeline();
    phrase_set_pos(&s_pt, 0);
    s_state = ENG_STOPPED;
    LOGI("engine", "%s: %u Hz, %u ch, %u s", path, s_src.fs, s_src.ch, s_src.duration_ms / 1000u);
    return 0;
}

void engine_close(void)
{
    s_state = ENG_STOPPED;
    if (s_open) source_close(&s_src);
    s_open = 0;
    s_path[0] = 0;
}

const char *engine_path(void) { return s_path; }

/*
 * Lend s_ts.buf (TS_BUF_FRAMES * 2 ch * 2 bytes = 16 KB) to the practice
 * comparison as DTW workspace. Playback is paused at once (no fade). The
 * next engine_play() re-seeks, which rebuilds the time-stretch state.
 * 把 s_ts.buf（TS_BUF_FRAMES * 2 声道 * 2 字节 = 16 KB）借给练习比对用作
 * DTW 工作区。播放立即暂停（不淡出）。下一次 engine_play() 会重新跳转，
 * 从而重建变速不变调的状态。
 *
 * Safety of the loan: flush_pipeline() / reconfigure() would overwrite the
 * borrowed memory (ts_init clears s_ts). That cannot happen today: the only
 * borrower, analyse() in app/practice.c, calls engine_scratch(),
 * dtw_set_workspace() and compare_run() back to back. compare_run() blocks
 * the main loop, so no seek, route or voice-mode change can run, and the
 * interrupts never call into this pipeline code. The memory is only in use
 * during that one call.
 * 借用的安全性：flush_pipeline() / reconfigure() 会覆盖被借出的内存
 * （ts_init 会清空 s_ts）。目前这不可能发生：唯一的借用者是 app/practice.c 中的
 * analyse()，它紧接着依次调用 engine_scratch()、dtw_set_workspace() 和
 * compare_run()。compare_run() 会阻塞主循环，因此不会发生跳转、路由或语音模式
 * 变化，而中断也从不调用这部分流水线代码。该内存只在那一次调用期间被使用。
 * HINT: a new borrower must keep the same rule: use the memory only
 *       synchronously, with no engine_* call before it is done, and call
 *       engine_scratch() again (and dtw_set_workspace()) for every use.
 * 提示：新的借用者必须遵守同样的规则：只能同步使用该内存，用完之前不得调用任何
 *       engine_* 函数，并且每次使用都要重新调用 engine_scratch()
 *       （以及 dtw_set_workspace()）。
 */
void *engine_scratch(uint32_t *bytes)
{
    if (s_state == ENG_PLAYING) s_state = ENG_PAUSED;     /* no fade: caller wants silence anyway / 不淡出：调用者本来就需要静音 */
    s_pausing = 0;
    s_draining = 0;
    s_scratch_lent = 1;
    *bytes = sizeof s_ts.buf;
    return s_ts.buf;
}

/* Start or resume with a 10 ms fade-in. From ENG_ENDED it restarts at 0. */
/* 以 10 ms 淡入开始或恢复播放。从 ENG_ENDED 状态则从 0 重新开始。 */
void engine_play(void)
{
    if (!s_open) return;
    if (s_scratch_lent) engine_seek_ms(engine_pos_ms());  /* buffer was borrowed: rebuild / 缓冲区曾被借出：重建 */
    if (s_state == ENG_ENDED) engine_seek_ms(0);
    s_gain = 0.0f;                                   /* s_gain_step: see flush_pipeline() / s_gain_step：见 flush_pipeline() */
    s_pausing = 0;
    /* The FIFO is empty after a completed pause (it was drained) or holds
     * the faded tail if a drain is cut short: either way nothing stale
     * plays, and the fade-in follows. Flag the refill first, end the drain,
     * then let the ISR read (volatile stores happen in this order).
     * 暂停完成后 FIFO 是空的（已被排空）；若排空被中途打断，则 FIFO 中是已淡出的
     * 尾部：两种情况下都不会播放过时的音频，随后进行淡入。先标记重新填充，
     * 再结束排空，最后让 ISR 读取（volatile 写入按此顺序发生）。 */
    s_refilling = 1;
    s_draining = 0;
    s_state = ENG_PLAYING;
}

void engine_pause(void)
{
    if (s_state == ENG_PLAYING && !s_draining) s_pausing = 1;   /* fades out in engine_process / 在 engine_process 中淡出 */
}

void engine_toggle(void)
{
    /* while a pause is fading or draining, a second press resumes */
    /* 暂停正在淡出或排空时，再按一次会恢复播放 */
    if (s_state == ENG_PLAYING && !s_pausing && !s_draining) engine_pause(); else engine_play();
}

void engine_stop(void)
{
    s_state = ENG_STOPPED;
    s_pausing = 0;
    engine_clear_loop();
    s_stop_at = 0;
    engine_seek_ms(0);
}

/*
 * Jump to `ms` (clamped to the duration). Everything buffered is thrown
 * away, so there is a short gap; while playing, the gain restarts at 0 and
 * fades in, so the new position starts without a click. Seeking from
 * ENG_ENDED leaves the engine paused at the new spot.
 * 跳转到 `ms`（限制在时长范围内）。所有已缓冲的数据都被丢弃，因此会有短暂的间隙；
 * 播放中时增益从 0 重新开始并淡入，使新位置开始时没有咔嗒声。
 * 从 ENG_ENDED 状态跳转后，引擎停在新位置处于暂停状态。
 * HINT: seek precision depends on the source: WAV is sample exact, MP3 is
 *       estimated from bytes (Xing TOC or average bitrate), see mp3_reader.c.
 * 提示：跳转精度取决于数据源：WAV 精确到样本，MP3 则根据字节数估算
 *       （Xing TOC 或平均码率），见 mp3_reader.c。
 */
void engine_seek_ms(uint32_t ms)
{
    if (!s_open) return;
    if (s_src.duration_ms && ms > s_src.duration_ms) ms = s_src.duration_ms;
    source_seek_ms(&s_src, ms);
    flush_pipeline();
    s_base_ms = ms;
    phrase_set_pos(&s_pt, (uint64_t)ms * s_rate / 1000u);
    if (s_state == ENG_PLAYING) { s_gain = 0.0f; s_pausing = 0; }
    if (s_state == ENG_ENDED) s_state = ENG_PAUSED;
}

void engine_seek_rel(int32_t d)
{
    int64_t t = (int64_t)engine_pos_ms() + d;
    engine_seek_ms(t < 0 ? 0u : (uint32_t)t);
}

eng_state_t engine_state(void) { return s_state; }

/*
 * Position in the FILE's timeline (ms), not wall-clock: ts_source_pos()
 * counts input frames at the engine rate since the last flush and advances
 * at speed x real time. It is the stretcher's read position, so it runs
 * ahead of what is audible by the FIFO depth (up to ~46 ms).
 * 文件时间轴上的位置（ms），而非墙上时钟：ts_source_pos() 统计自上次冲刷以来
 * 以引擎采样率计的输入帧数，以“速度 x 实际时间”前进。它是变速器的读取位置，
 * 因此比实际听到的声音超前一个 FIFO 深度（最多约 46 ms）。
 */
uint32_t engine_pos_ms(void)
{
    if (!s_open || !s_rate) return 0;
    return s_base_ms + (uint32_t)(ts_source_pos(&s_ts) * 1000u / s_rate);
}

uint32_t engine_duration_ms(void) { return s_open ? s_src.duration_ms : 0u; }

/* Live speed change: the stretcher applies it from its next grain (10 ms). */
/* 实时改变速度：变速器从下一个颗粒（10 ms）开始应用。 */
void engine_set_speed(float speed)
{
    s_speed = AB_CLAMP(speed, TS_SPEED_MIN, TS_SPEED_MAX);
    ts_set_speed(&s_ts, s_speed);
}
float engine_speed(void) { return s_speed; }

void engine_set_volume(uint32_t pct) { s_volume = pct > 100u ? 100u : pct; apply_volume(); }
uint32_t engine_volume(void) { return s_volume; }

void engine_set_route(out_route_t r, int bt_hfp)
{
    s_route = (int)r;
    (void)bt_hfp;                                   /* Bluetooth always runs the module at 48 kHz / 蓝牙时模块始终运行在 48 kHz */
    reconfigure();
    apply_volume();
}
out_route_t engine_route(void) { return (out_route_t)s_route; }
/* Voice mode forces a 16 kHz engine (features, pitch and recorder need FEAT_FS). */
/* 语音模式强制引擎使用 16 kHz（特征、音高和录音都需要 FEAT_FS）。 */
void engine_set_voice_mode(int on) { s_voice = on; reconfigure(); }
uint32_t engine_out_rate(void) { return s_rate; }

/* A-B loop, checked in pump() after every chunk: at B it seeks back to A. */
/* A-B 循环，在 pump() 中每处理一个 chunk 后检查：到达 B 时跳回 A。 */
void engine_set_loop(uint32_t a, uint32_t b)
{
    if (a >= b) { engine_clear_loop(); return; }
    s_loop_a = a; s_loop_b = b;
}
void engine_clear_loop(void) { s_loop_a = s_loop_b = 0; }
int  engine_loop(uint32_t *a, uint32_t *b) { *a = s_loop_a; *b = s_loop_b; return s_loop_b > s_loop_a; }
void engine_stop_at(uint32_t ms) { s_stop_at = ms; }

/* Last known phrase start <= ms (s_phr[] is sorted ascending). */
/* 最后一个 <= ms 的已知语句起点（s_phr[] 按升序排列）。 */
int engine_phrase_start_before(uint32_t ms, uint32_t *start)
{
    for (int32_t i = (int32_t)s_nphr - 1; i >= 0; i--)
        if (s_phr[i] <= ms) { *start = s_phr[i]; return 1; }
    return 0;
}

/* First known phrase start > ms. Only parts already played are known. */
/* 第一个 > ms 的已知语句起点。只有已经播放过的部分才是已知的。 */
int engine_phrase_start_after(uint32_t ms, uint32_t *start)
{
    for (uint32_t i = 0; i < s_nphr; i++)
        if (s_phr[i] > ms) { *start = s_phr[i]; return 1; }
    return 0;
}

/* Pop the pending live phrase event (one slot). An END is never overwritten
 * by a later START (see fill_stage), because END is what the callers act on
 * (gap mode, practice phrase end); starts are kept in s_phr[] anyway. One
 * call empties the slot, which is how callers drop stale events.
 * 取出待处理的实时语句事件（只有一个槽位）。END 永远不会被之后的 START 覆盖
 * （见 fill_stage），因为调用者依据的是 END（间隙模式、练习语句结束）；
 * 起点反正已保存在 s_phr[] 中。一次调用即清空槽位，调用者借此丢弃过时的事件。 */
phrase_ev_t engine_phrase_event(uint32_t *ms)
{
    phrase_ev_t e = s_ph_ev;
    *ms = s_ph_ev_ms;
    s_ph_ev = PH_NONE;
    return e;
}

void engine_set_ref_tap(feat_stream_t *fs) { s_tap = fs; }

/* Clearing the FIFO on enable drops stale audio from an earlier session. */
/* 使能时清空 FIFO，丢弃之前会话遗留的过时音频。 */
void engine_mic_enable(int on)
{
    if (on) { __disable_irq(); rb_clear(&s_mic); __enable_irq(); }
    s_mic_on = on;
}
uint32_t engine_mic_read(int16_t *dst, uint32_t max) { return rb_read(&s_mic, dst, max); }
uint32_t engine_mic_overruns(void) { return s_mic_overruns; }
uint32_t engine_underruns(void) { return s_underruns; }

/*
 * UI beep of `hz` for `ms`, mixed in by the TX interrupt at the I2S rate
 * (so it also sounds while paused or stopped). Phase increment for a 2^32
 * phase accumulator: inc = hz * 2^32 / fs.
 * 频率 `hz`、时长 `ms` 的 UI 提示音，由 TX 中断以 I2S 采样率混入
 * （因此暂停或停止时也能响）。2^32 相位累加器的相位增量：inc = hz * 2^32 / fs。
 * HINT: a new beep restarts the current one; the three variables are written
 *       without IRQ protection, which at worst glitches one DMA buffer.
 * 提示：新的提示音会重新开始当前的提示音；这三个变量的写入没有中断保护，
 *       最坏情况下会让一个 DMA 缓冲区出现毛刺。
 */
void engine_beep(uint16_t hz, uint16_t ms)
{
    uint32_t fs = i2s_audio_rate();                 /* the beep is mixed in at the I2S rate / 提示音以 I2S 采样率混入 */
    if (!fs) return;
    s_beep_inc = (uint32_t)(((uint64_t)hz << 32) / fs);
    s_beep_phase = 0;
    s_beep_left = (uint32_t)ms * fs / 1000u;
}

/* =================== pipeline =========================================== */
/* =================== 流水线 ============================================= */

/* Decode + resample into the stage buffer; feed the phrase tracker / tap. */
/* 解码 + 重采样到 stage 缓冲区；送入语句跟踪器 / 分接。 */
/*
 * Returns 0 only at end of file. s_stage_n may be 0 even when it returns 1
 * (the resampler consumes 3 frames to prime its history before it emits);
 * pump() just loops again. The taps see audio at the engine rate BEFORE the
 * time-stretch, so phrase times and reference features are in file time,
 * independent of the playback speed.
 * 只有在文件结束时才返回 0。即使返回 1，s_stage_n 也可能为 0（重采样器在输出之前
 * 要先消耗 3 帧来预填充历史）；pump() 只需再循环一次。分接看到的是变速之前、
 * 引擎采样率下的音频，因此语句时间和参考特征都基于文件时间，与播放速度无关。
 */
static int fill_stage(void)
{
    if (s_in_pos >= s_in_n) {
        s_in_n = source_read(&s_src, s_in, IN_FRAMES);
        s_in_pos = 0;
        if (!s_in_n) return 0;
    }
    uint32_t used;
    s_stage_n = rs_process(&s_rs, s_in + s_in_pos * s_src.ch, s_in_n - s_in_pos, s_stage, STAGE_FRAMES, &used);
    s_in_pos += used;
    s_stage_pos = 0;

    rs_mix_mono(s_stage, s_stage_n, s_src.ch, s_mono);
    /* ev[].pos is in engine-rate samples since phrase_set_pos(), i.e. the
     * same file timeline as s_base_ms.
     * ev[].pos 是自 phrase_set_pos() 以来以引擎采样率计的样本数，
     * 即与 s_base_ms 相同的文件时间轴。 */
    phrase_evt_t ev[4];
    int ne = phrase_feed(&s_pt, s_mono, s_stage_n, ev, 4);
    for (int i = 0; i < ne; i++) {
        uint32_t ms = (uint32_t)(ev[i].pos * 1000u / s_rate);
        if (ev[i].type == PHRASE_EVT_START) add_phrase(ms);
        /* One pump() can run several fill_stage() calls before the app polls,
         * so END + START may arrive together. Keep an unread END: a START
         * must not replace it. A newer END does replace an older one.
         * 在应用轮询之前，一次 pump() 可能执行多次 fill_stage()，因此 END + START
         * 可能同时到达。保留未读的 END：START 不能替换它。较新的 END 会替换较旧的。 */
        phrase_ev_t e = ev[i].type == PHRASE_EVT_START ? PH_START : PH_END;
        if (e == PH_END || s_ph_ev != PH_END) { s_ph_ev = e; s_ph_ev_ms = ms; }
    }
    /* Features are defined at 16 kHz only; at other rates the tap is skipped. */
    /* 特征只在 16 kHz 下定义；其他采样率下跳过分接。 */
    if (s_tap && s_rate == FEAT_FS) feat_push(s_tap, s_mono, s_stage_n);

    /* Widen mono to stereo in place. Going backwards is safe: frame i writes
     * indices 2i and 2i+1, which are >= i, and lower mono samples are still
     * unread at that point.
     * 原地把单声道扩展为立体声。倒序处理是安全的：第 i 帧写入索引 2i 和 2i+1，
     * 它们都 >= i，而此时更低位置的单声道样本尚未被读取。 */
    if (s_src.ch == 1u)                                      /* mono -> stereo, in place backwards / 单声道 -> 立体声，原地倒序 */
        for (int32_t i = (int32_t)s_stage_n - 1; i >= 0; i--) { s_stage[2 * i + 1] = s_stage[i]; s_stage[2 * i] = s_stage[i]; }
    return 1;
}

/*
 * Fill the output FIFO while it has room for one CHUNK. A small pull-driven
 * loop:
 *   1. try to pull CHUNK frames from the time-stretcher;
 *   2. if it has none, push the rest of s_stage into it;
 *   3. if s_stage is used up, decode/resample more (fill_stage);
 *   4. at EOF, flush the stretcher and, once the FIFO has drained, ENDED.
 * Then fade and volume, write to the FIFO, and check pause / A-B / stop-at.
 * Work per call is bounded by the free FIFO space (at most one FIFO's worth
 * of decode + stretch).
 * 只要输出 FIFO 还有一个 CHUNK 的空间就持续填充。这是一个由拉取驱动的小循环：
 *   1. 尝试从变速器拉取 CHUNK 帧；
 *   2. 若没有可拉取的，把 s_stage 的剩余部分推入变速器；
 *   3. 若 s_stage 已用完，则解码/重采样更多数据（fill_stage）；
 *   4. 到达 EOF 时冲刷变速器，待 FIFO 排空后进入 ENDED。
 * 然后做淡入淡出和音量处理，写入 FIFO，并检查暂停 / A-B / stop-at。
 * 每次调用的工作量受 FIFO 空闲空间限制（最多一个 FIFO 容量的解码 + 变速）。
 *
 * Pause (and stop-at) in two steps, so the fade-out is actually heard:
 *   1. pump() ramps the gain to 0 over 10 ms and writes that to the FIFO;
 *      when the gain reaches 0 it sets s_draining and stops producing.
 *   2. The state stays ENG_PLAYING, so the ISR keeps playing the FIFO (the
 *      remaining audio, then the fade). engine_process() sets ENG_PAUSED
 *      once the FIFO is empty. (Before, ENG_PAUSED was set at step 1, the
 *      ISR stopped mid-FIFO, the audio was cut without the fade, and the
 *      stale rest played on resume.)
 * The pipeline position is right after the fade, so resume continues there
 * with a fade-in, from an empty FIFO. Takes up to one FIFO (~46 ms) longer
 * before engine_state() reports ENG_PAUSED.
 * 暂停（以及 stop-at）分两步进行，以确保淡出确实能被听到：
 *   1. pump() 在 10 ms 内把增益降到 0 并写入 FIFO；
 *      增益到达 0 时设置 s_draining 并停止生成数据。
 *   2. 状态保持 ENG_PLAYING，因此 ISR 继续播放 FIFO（先是剩余音频，然后是淡出）。
 *      FIFO 为空后，engine_process() 设置 ENG_PAUSED。（以前在第 1 步就设置
 *      ENG_PAUSED，ISR 在 FIFO 中途停止，音频被截断而没有淡出，
 *      恢复播放时还会播出过时的剩余部分。）
 * 流水线位置正好在淡出之后，因此恢复时从空 FIFO 开始、带淡入地从那里继续。
 * engine_state() 报告 ENG_PAUSED 的时间最多会推迟一个 FIFO 时长（约 46 ms）。
 */
static void pump(void)
{
    while (rb_space(&s_out) >= CHUNK * 2u) {
        uint32_t n = ts_pull(&s_ts, s_tmp, CHUNK);
        if (n == 0) {
            if (s_stage_pos < s_stage_n) {
                s_stage_pos += ts_push(&s_ts, s_stage + s_stage_pos * 2u, s_stage_n - s_stage_pos);
                continue;
            }
            if (s_eof) {
                if (rb_count(&s_out) == 0) { s_state = ENG_ENDED; LOGI("engine", "end of file"); }
                return;
            }
            if (!fill_stage()) { s_eof = 1; ts_flush(&s_ts); }
            continue;
        }
        /* fade in / out and volume */
        /* 淡入 / 淡出和音量 */
        /* Linear ramp per frame towards target (0 when pausing, else 1), so a
         * pause or seek never cuts the waveform abruptly. Float is cheap on
         * the M4F FPU; the (int16_t) cast cannot overflow since g <= 1.
         * 每帧线性逼近目标值（暂停时为 0，否则为 1），因此暂停或跳转绝不会突然截断
         * 波形。在 M4F 的 FPU 上浮点运算开销很小；由于 g <= 1，(int16_t) 转换不会溢出。 */
        float target = s_pausing ? 0.0f : 1.0f;
        for (uint32_t i = 0; i < n; i++) {
            if (s_gain < target) { s_gain += s_gain_step; if (s_gain > target) s_gain = target; }
            else if (s_gain > target) { s_gain -= s_gain_step; if (s_gain < target) s_gain = target; }
            float g = s_gain * s_vol_gain;
            s_tmp[2u * i]      = (int16_t)((float)s_tmp[2u * i] * g);
            s_tmp[2u * i + 1u] = (int16_t)((float)s_tmp[2u * i + 1u] * g);
        }
        /* Never short: the loop condition guaranteed CHUNK frames of space. */
        /* 不会写不完：循环条件已保证有 CHUNK 帧的空间。 */
        rb_write(&s_out, s_tmp, n * 2u);

        /* fade complete: let the ISR play out the FIFO (step 2 above) */
        /* 淡出完成：让 ISR 把 FIFO 播完（上面的第 2 步） */
        if (s_pausing && s_gain <= 0.0f) { s_pausing = 0; s_draining = 1; return; }

        /* Loop and stop-at are checked once per chunk (CHUNK = 256 frames,
         * 5-16 ms depending on the rate), so they fire up to a chunk late.
         * 循环和 stop-at 每个 chunk 检查一次（CHUNK = 256 帧，视采样率为
         * 5-16 ms），因此最多会晚一个 chunk 触发。 */
        uint32_t pos = engine_pos_ms();
        if (s_loop_b > s_loop_a && pos >= s_loop_b) { engine_seek_ms(s_loop_a); return; }
        if (s_stop_at && pos >= s_stop_at) { s_stop_at = 0; s_pausing = 1; }
    }
}

/* Main-loop entry: call often (app_loop calls it twice per pass). Does
 * nothing unless a file is open and playing.
 * HINT: when adding a slow main-loop task, call engine_process() between its
 *       steps, as app_loop() does, so the output FIFO never runs dry.
 * 主循环入口：请频繁调用（app_loop 每轮调用两次）。只有在文件已打开且正在播放时
 * 才会做事。
 * 提示：新增耗时的主循环任务时，请像 app_loop() 那样在其各步骤之间调用
 *       engine_process()，使输出 FIFO 永远不会耗尽。 */
void engine_process(void)
{
    if (s_open && s_state == ENG_PLAYING) {
        if (s_draining) {
            /* Pause step 2: wait until the ISR has played the fade. Set the
             * state before clearing the flag, so the ISR (which reads only
             * while ENG_PLAYING) never counts this empty FIFO as an underrun.
             * 暂停第 2 步：等待 ISR 播完淡出部分。先设置状态再清除标志，
             * 这样 ISR（只在 ENG_PLAYING 时读取）就不会把这个空 FIFO 计为欠载。 */
            if (rb_count(&s_out) == 0) { s_state = ENG_PAUSED; s_draining = 0; }
            return;
        }
        pump();
    }
}
