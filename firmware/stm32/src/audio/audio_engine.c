/* audio_engine.c -- see audio_engine.h */
/*
 * The playback / capture pipeline, i.e. the "heart" of the device.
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
 * and then in the DMA INTERRUPT (i2s_tx_fill, called per half-buffer):
 *
 *   rb_read()       FIFO -> DMA half-buffer (or silence on underrun)
 *   up3_run()       only on Bluetooth + 16 kHz engine: 16 -> 48 kHz (rate3.c)
 *   beep mix        UI beep, generated at the I2S rate
 *
 * Capture: i2s_rx_data (DMA interrupt) takes the left slot (or down3 for
 * Bluetooth 48 -> 16 kHz) and writes mono samples to the mic FIFO s_mic;
 * the recorder (recorder.c) reads it from the main loop.
 *
 * Contexts and sharing:
 *   - s_out / s_mic are SPSC ring buffers (ringbuf.h): one side is the ISR,
 *     the other the main loop, so they need no lock for normal read/write.
 *     rb_clear() moves the consumer index from the "wrong" side, which is why
 *     it is wrapped in __disable_irq() when called from the main loop.
 *   - s_state is read by the ISR: only ENG_PLAYING drains the output FIFO.
 *   - s_x3, s_up3, s_down3 are changed only with interrupts disabled.
 *   - Everything under "main-loop state" must never be touched by an ISR.
 *
 * Buffer sizing:
 *   - OUT_FIFO is the latency/robustness trade-off: the longest a main-loop
 *     step may block without an audible dropout (see docs/architecture.md
 *     section 3: 2048 frames = 46 ms at 44.1 kHz, 43 ms at 48 kHz).
 *   - MIC_FIFO is larger (512 ms at 16 kHz) because the recorder's SD writes
 *     can stall for a long time while the card allocates clusters.
 *   - Both are powers of two (ringbuf.h requirement).
 *
 * Rate selection (choose_rate / choose_i2s_rate): see the table in
 * audio_engine.h and docs/architecture.md section 4.
 *
 * HINT: the console `status` command prints the underrun and mic-overrun
 *       counters. Rising underruns while playing = some main-loop step blocks
 *       longer than the output FIFO lasts (OLED, SD, a long compare_run...).
 *       Find it before enlarging OUT_FIFO: RAM is almost full (~4 KB free).
 *       Intentional gaps (refilling after a seek/resume, draining the fade
 *       at pause, end of file) are not counted, so every count is real.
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
 * two int16), a "sample" is one int16 value. */
#define CHUNK        256u               /* frames per pump step                */
#define OUT_FIFO     2048u              /* stereo frames (46 ms at 44.1 kHz)   */
#define MIC_FIFO     8192u              /* mono samples (512 ms at 16 kHz): rides out SD write stalls */
/* IN_FRAMES: frames per source_read() (decoder output, file rate).
 * STAGE_FRAMES: resampler output capacity per fill_stage(). When upsampling,
 * 512 input frames can need more than 1024 outputs (22.05 -> 48 kHz: ~1115);
 * rs_process() then stops at the cap and the rest of s_in is used next time. */
#define IN_FRAMES    512u
#define STAGE_FRAMES 1024u
/* Phrase starts remembered per file (PREV/NEXT sentence, practice). */
#define MAX_PHRASES  256u

/* ---- state shared with the DMA interrupts ---- */
/* s_out_mem: OUT_FIFO stereo frames = 4096 int16 = 8 KB of SRAM. */
static int16_t           s_out_mem[OUT_FIFO * 2u];
static ringbuf_t         s_out;
/* s_mic_mem: 8192 mono int16 = 16 KB of SRAM. */
static int16_t           s_mic_mem[MIC_FIFO];
static ringbuf_t         s_mic;
/* Which I2S port is "live" (ROUTE_WIRED = I2S2 codec, ROUTE_BT = I2S3 module).
 * The other port keeps running but gets silence and its RX data is ignored. */
static volatile int      s_route = ROUTE_WIRED;
static volatile int      s_mic_on;
static volatile uint32_t s_underruns, s_mic_overruns;
/* UI beep: a 32-bit phase accumulator walking a 256-entry sine table.
 * s_beep_left counts I2S frames still to play. */
static volatile uint32_t s_beep_left, s_beep_phase, s_beep_inc;
static int16_t           s_sine[256];
/* x3: the engine runs at 16 kHz but I2S3 (Bluetooth module) at 48 kHz,
 * converted here in the interrupt (rate3.h). Set only with the IRQs off. */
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
 *   The FIFO running dry is the expected end, not an underrun. */
static volatile int      s_refilling, s_draining;

/* ---- main-loop state ---- */
/* s_src: open file + its decoder (WAV or MP3). s_rs: file rate -> engine rate.
 * s_ts: WSOLA time-stretch, ~26 KB; its input ring doubles as the DTW scratch
 * (engine_scratch). s_pt: live pause detector that builds the phrase list. */
static source_t    s_src;
static int         s_open;
static char        s_path[128];
static resampler_t s_rs;
static ts_t        s_ts;
static phrase_tracker_t s_pt;

/* s_in: decoded file frames (s_src.ch channels), s_in_pos = next unused frame.
 * s_stage: resampled frames, ALWAYS stereo after fill_stage(); s_stage_pos =
 * next frame not yet accepted by ts_push(). s_mono: mono copy for the taps.
 * s_tmp: one CHUNK of time-stretched stereo output before gain. */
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
 * s_scratch_lent: s_ts.buf is lent out (engine_scratch), rebuild before play. */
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

/*
 * Called by the I2S driver from the TX DMA interrupt (half / full transfer)
 * for EACH running port: fill `frames` stereo frames at the I2S rate into
 * dst. Must be short (a few us): only copying, the x3 filter and the beep.
 *
 * - Not the active route -> silence.
 * - Not ENG_PLAYING -> silence (the FIFO is left untouched; it is empty
 *   anyway after a pause, see the drain note above pump()).
 * - FIFO short -> the rest is zero-filled and counted as an underrun, except
 *   where running dry is expected: end of file (s_eof), refilling after a
 *   flush or resume (s_refilling), draining the pause fade (s_draining).
 */
void i2s_tx_fill(i2s_port_t port, int16_t *dst, uint32_t frames)
{
    uint32_t n = frames * 2u, got = 0;
    if ((int)port == s_route) {
        if (s_x3) {
            /* 16 kHz engine -> 48 kHz module: read a third, interpolate x3 */
            /* I2S_HALF_FRAMES (240) is a multiple of 3, so frames/3 is exact:
             * 80 engine frames in, 240 I2S frames out. `lo` is on the ISR
             * stack (320 bytes). up3 keeps its filter history between calls,
             * so consecutive half-buffers join without a seam. */
            int16_t lo[(I2S_HALF_FRAMES / 3u) * 2u];
            uint32_t m = (frames / 3u) * 2u;
            if (s_state == ENG_PLAYING) {
                got = rb_read(&s_out, lo, m);
                if (got < m && !s_eof && !s_refilling && !s_draining) s_underruns++;
                if (got == m) s_refilling = 0;              /* audio flows again */
            }
            if (got < m) memset(lo + got, 0, (m - got) * sizeof(int16_t));
            up3_run(&s_up3, lo, frames / 3u, dst);
        } else {
            if (s_state == ENG_PLAYING) {
                got = rb_read(&s_out, dst, n);
                if (got < n && !s_eof && !s_refilling && !s_draining) s_underruns++;
                if (got == n) s_refilling = 0;              /* audio flows again */
            }
            if (got < n) memset(dst + got, 0, (n - got) * sizeof(int16_t));
        }
        /* Beep: the top 8 bits of the 32-bit phase index the sine table, so
         * s_beep_inc = hz * 2^32 / fs (see engine_beep). Music is halved
         * (-6 dB) under the beep so the sum rarely clips; ab_sat16 catches
         * the rest. */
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
 */
void i2s_rx_data(i2s_port_t port, const int16_t *src, uint32_t frames)
{
    if (!s_mic_on || (int)port != s_route) return;
    /* ISR stack buffer (480 bytes); the clamp below protects it. */
    int16_t mono[I2S_HALF_FRAMES];
    if (frames > I2S_HALF_FRAMES) frames = I2S_HALF_FRAMES;
    uint32_t n;
    if (s_x3) {
        n = down3_run(&s_down3, src, frames, mono);          /* 48 kHz module -> 16 kHz */
    } else {
        for (uint32_t i = 0; i < frames; i++) mono[i] = src[2u * i];   /* left slot */
        n = frames;
    }
    if (rb_write(&s_mic, mono, n) < n) s_mic_overruns++;
}

/* =================== helpers ============================================ */

/* Engine rate (what the pipeline, recorder and features run at). */
/* HINT: to add a route or mode with its own rate, extend this function and
 *       choose_i2s_rate() together; reconfigure() does the rest, as long as
 *       the I2S rate is one PLLI2S can make (clock_audio_rate_supported()). */
static uint32_t choose_rate(void)
{
    if (s_voice) return 16000u;                     /* practice: speech features at 16 kHz */
    if (s_route == ROUTE_BT) return BT_I2S_RATE;    /* module is fixed at 48 kHz */
    if (s_open && clock_audio_rate_supported(s_src.fs)) return s_src.fs;
    return 44100u;
}

/* I2S rate. Bluetooth: always 48 kHz (the module's fixed format); the 16 kHz
 * voice engine is converted x3 in the interrupts. Wired: the engine rate. */
static uint32_t choose_i2s_rate(uint32_t engine_rate)
{
    return s_route == ROUTE_BT ? BT_I2S_RATE : engine_rate;
}

/*
 * Drop all buffered audio and restart the resampler and time-stretcher at
 * the current s_rate. Called on seek, open and rate change. The source
 * itself is not moved: callers seek it first. Main loop only.
 * Note ts_init() rewrites s_ts.buf, which ends any engine_scratch() loan.
 */
static void flush_pipeline(void)
{
    /* A pause that was fading or draining completes right here (the faded
     * audio is being thrown away), so a seek during a pause does not
     * restart playback. */
    if ((s_pausing || s_draining) && s_state == ENG_PLAYING) s_state = ENG_PAUSED;
    s_pausing = 0;
    s_draining = 0;
    /* rb_clear() writes the consumer index, which the ISR normally owns.
     * s_refilling is set in the same IRQ-off window, so the ISR cannot see
     * the empty FIFO without the flag, nor clear the flag before the clear. */
    __disable_irq();
    rb_clear(&s_out);
    s_refilling = 1;
    __enable_irq();
    /* Fade step for the CURRENT rate: 0 -> 1 in 10 ms (s_rate frames per s).
     * Recomputed here because every rate change goes through this function. */
    if (s_rate) s_gain_step = 1.0f / (0.010f * (float)s_rate);
    s_in_n = s_in_pos = 0;
    s_stage_n = s_stage_pos = 0;
    if (s_open) rs_init(&s_rs, s_src.fs, s_rate, s_src.ch);
    /* Always 2 channels: fill_stage() widens mono files before ts_push(). */
    ts_init(&s_ts, s_rate, 2);
    ts_set_speed(&s_ts, s_speed);
    s_eof = 0;
    s_scratch_lent = 0;
}

/* Wired: the WM8960 does the volume in hardware (keeps full sample
 * resolution). Bluetooth: no codec in the path, so scale the samples. */
static void apply_volume(void)
{
    if (s_route == ROUTE_WIRED) {
        wm8960_set_volume(s_volume);
        s_vol_gain = 1.0f;
    } else {
        float v = (float)s_volume / 100.0f;
        s_vol_gain = v * v;                         /* perceptual curve for the digital gain */
    }
}

/*
 * Bring engine rate, I2S rate and the x3 converter in line with the current
 * route / voice mode / file. No-op if nothing changed. Otherwise it restarts
 * I2S (short silence), resets the rate3 filters and the mic FIFO with IRQs
 * off, rebuilds the pipeline and re-seeks the source to the same position.
 * Main loop only.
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
 */
static void add_phrase(uint32_t ms)
{
    for (uint32_t i = 0; i < s_nphr; i++)
        if ((s_phr[i] > ms ? s_phr[i] - ms : ms - s_phr[i]) < 300u) return;    /* already known */
    if (s_nphr >= MAX_PHRASES) return;
    /* insertion-sort step: shift larger entries up by one */
    uint32_t i = s_nphr++;
    while (i > 0 && s_phr[i - 1u] > ms) { s_phr[i] = s_phr[i - 1u]; i--; }
    s_phr[i] = ms;
}

/* =================== public API ========================================= */

/* Call once at start-up, after the I2S driver and the codec are set up. */
void engine_init(void)
{
    /* Beep table: one sine period, amplitude 6000 (about -15 dBFS). */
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
    s_rate = 0;                                      /* force: file rate may differ */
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
 *
 * Safety of the loan: flush_pipeline() / reconfigure() would overwrite the
 * borrowed memory (ts_init clears s_ts). That cannot happen today: the only
 * borrower, analyse() in app/practice.c, calls engine_scratch(),
 * dtw_set_workspace() and compare_run() back to back. compare_run() blocks
 * the main loop, so no seek, route or voice-mode change can run, and the
 * interrupts never call into this pipeline code. The memory is only in use
 * during that one call.
 * HINT: a new borrower must keep the same rule: use the memory only
 *       synchronously, with no engine_* call before it is done, and call
 *       engine_scratch() again (and dtw_set_workspace()) for every use.
 */
void *engine_scratch(uint32_t *bytes)
{
    if (s_state == ENG_PLAYING) s_state = ENG_PAUSED;     /* no fade: caller wants silence anyway */
    s_pausing = 0;
    s_draining = 0;
    s_scratch_lent = 1;
    *bytes = sizeof s_ts.buf;
    return s_ts.buf;
}

/* Start or resume with a 10 ms fade-in. From ENG_ENDED it restarts at 0. */
void engine_play(void)
{
    if (!s_open) return;
    if (s_scratch_lent) engine_seek_ms(engine_pos_ms());  /* buffer was borrowed: rebuild */
    if (s_state == ENG_ENDED) engine_seek_ms(0);
    s_gain = 0.0f;                                   /* s_gain_step: see flush_pipeline() */
    s_pausing = 0;
    /* The FIFO is empty after a completed pause (it was drained) or holds
     * the faded tail if a drain is cut short: either way nothing stale
     * plays, and the fade-in follows. Flag the refill first, end the drain,
     * then let the ISR read (volatile stores happen in this order). */
    s_refilling = 1;
    s_draining = 0;
    s_state = ENG_PLAYING;
}

void engine_pause(void)
{
    if (s_state == ENG_PLAYING && !s_draining) s_pausing = 1;   /* fades out in engine_process */
}

void engine_toggle(void)
{
    /* while a pause is fading or draining, a second press resumes */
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
 * HINT: seek precision depends on the source: WAV is sample exact, MP3 is
 *       estimated from bytes (Xing TOC or average bitrate), see mp3_reader.c.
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
 */
uint32_t engine_pos_ms(void)
{
    if (!s_open || !s_rate) return 0;
    return s_base_ms + (uint32_t)(ts_source_pos(&s_ts) * 1000u / s_rate);
}

uint32_t engine_duration_ms(void) { return s_open ? s_src.duration_ms : 0u; }

/* Live speed change: the stretcher applies it from its next grain (10 ms). */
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
    (void)bt_hfp;                                   /* Bluetooth always runs the module at 48 kHz */
    reconfigure();
    apply_volume();
}
out_route_t engine_route(void) { return (out_route_t)s_route; }
/* Voice mode forces a 16 kHz engine (features, pitch and recorder need FEAT_FS). */
void engine_set_voice_mode(int on) { s_voice = on; reconfigure(); }
uint32_t engine_out_rate(void) { return s_rate; }

/* A-B loop, checked in pump() after every chunk: at B it seeks back to A. */
void engine_set_loop(uint32_t a, uint32_t b)
{
    if (a >= b) { engine_clear_loop(); return; }
    s_loop_a = a; s_loop_b = b;
}
void engine_clear_loop(void) { s_loop_a = s_loop_b = 0; }
int  engine_loop(uint32_t *a, uint32_t *b) { *a = s_loop_a; *b = s_loop_b; return s_loop_b > s_loop_a; }
void engine_stop_at(uint32_t ms) { s_stop_at = ms; }

/* Last known phrase start <= ms (s_phr[] is sorted ascending). */
int engine_phrase_start_before(uint32_t ms, uint32_t *start)
{
    for (int32_t i = (int32_t)s_nphr - 1; i >= 0; i--)
        if (s_phr[i] <= ms) { *start = s_phr[i]; return 1; }
    return 0;
}

/* First known phrase start > ms. Only parts already played are known. */
int engine_phrase_start_after(uint32_t ms, uint32_t *start)
{
    for (uint32_t i = 0; i < s_nphr; i++)
        if (s_phr[i] > ms) { *start = s_phr[i]; return 1; }
    return 0;
}

/* Pop the pending live phrase event (one slot). An END is never overwritten
 * by a later START (see fill_stage), because END is what the callers act on
 * (gap mode, practice phrase end); starts are kept in s_phr[] anyway. One
 * call empties the slot, which is how callers drop stale events. */
phrase_ev_t engine_phrase_event(uint32_t *ms)
{
    phrase_ev_t e = s_ph_ev;
    *ms = s_ph_ev_ms;
    s_ph_ev = PH_NONE;
    return e;
}

void engine_set_ref_tap(feat_stream_t *fs) { s_tap = fs; }

/* Clearing the FIFO on enable drops stale audio from an earlier session. */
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
 * HINT: a new beep restarts the current one; the three variables are written
 *       without IRQ protection, which at worst glitches one DMA buffer.
 */
void engine_beep(uint16_t hz, uint16_t ms)
{
    uint32_t fs = i2s_audio_rate();                 /* the beep is mixed in at the I2S rate */
    if (!fs) return;
    s_beep_inc = (uint32_t)(((uint64_t)hz << 32) / fs);
    s_beep_phase = 0;
    s_beep_left = (uint32_t)ms * fs / 1000u;
}

/* =================== pipeline =========================================== */

/* Decode + resample into the stage buffer; feed the phrase tracker / tap. */
/*
 * Returns 0 only at end of file. s_stage_n may be 0 even when it returns 1
 * (the resampler consumes 3 frames to prime its history before it emits);
 * pump() just loops again. The taps see audio at the engine rate BEFORE the
 * time-stretch, so phrase times and reference features are in file time,
 * independent of the playback speed.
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
     * same file timeline as s_base_ms. */
    phrase_evt_t ev[4];
    int ne = phrase_feed(&s_pt, s_mono, s_stage_n, ev, 4);
    for (int i = 0; i < ne; i++) {
        uint32_t ms = (uint32_t)(ev[i].pos * 1000u / s_rate);
        if (ev[i].type == PHRASE_EVT_START) add_phrase(ms);
        /* One pump() can run several fill_stage() calls before the app polls,
         * so END + START may arrive together. Keep an unread END: a START
         * must not replace it. A newer END does replace an older one. */
        phrase_ev_t e = ev[i].type == PHRASE_EVT_START ? PH_START : PH_END;
        if (e == PH_END || s_ph_ev != PH_END) { s_ph_ev = e; s_ph_ev_ms = ms; }
    }
    /* Features are defined at 16 kHz only; at other rates the tap is skipped. */
    if (s_tap && s_rate == FEAT_FS) feat_push(s_tap, s_mono, s_stage_n);

    /* Widen mono to stereo in place. Going backwards is safe: frame i writes
     * indices 2i and 2i+1, which are >= i, and lower mono samples are still
     * unread at that point. */
    if (s_src.ch == 1u)                                      /* mono -> stereo, in place backwards */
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
        /* Linear ramp per frame towards target (0 when pausing, else 1), so a
         * pause or seek never cuts the waveform abruptly. Float is cheap on
         * the M4F FPU; the (int16_t) cast cannot overflow since g <= 1. */
        float target = s_pausing ? 0.0f : 1.0f;
        for (uint32_t i = 0; i < n; i++) {
            if (s_gain < target) { s_gain += s_gain_step; if (s_gain > target) s_gain = target; }
            else if (s_gain > target) { s_gain -= s_gain_step; if (s_gain < target) s_gain = target; }
            float g = s_gain * s_vol_gain;
            s_tmp[2u * i]      = (int16_t)((float)s_tmp[2u * i] * g);
            s_tmp[2u * i + 1u] = (int16_t)((float)s_tmp[2u * i + 1u] * g);
        }
        /* Never short: the loop condition guaranteed CHUNK frames of space. */
        rb_write(&s_out, s_tmp, n * 2u);

        /* fade complete: let the ISR play out the FIFO (step 2 above) */
        if (s_pausing && s_gain <= 0.0f) { s_pausing = 0; s_draining = 1; return; }

        /* Loop and stop-at are checked once per chunk (CHUNK = 256 frames,
         * 5-16 ms depending on the rate), so they fire up to a chunk late. */
        uint32_t pos = engine_pos_ms();
        if (s_loop_b > s_loop_a && pos >= s_loop_b) { engine_seek_ms(s_loop_a); return; }
        if (s_stop_at && pos >= s_stop_at) { s_stop_at = 0; s_pausing = 1; }
    }
}

/* Main-loop entry: call often (app_loop calls it twice per pass). Does
 * nothing unless a file is open and playing.
 * HINT: when adding a slow main-loop task, call engine_process() between its
 *       steps, as app_loop() does, so the output FIFO never runs dry. */
void engine_process(void)
{
    if (s_open && s_state == ENG_PLAYING) {
        if (s_draining) {
            /* Pause step 2: wait until the ISR has played the fade. Set the
             * state before clearing the flag, so the ISR (which reads only
             * while ENG_PLAYING) never counts this empty FIFO as an underrun. */
            if (rb_count(&s_out) == 0) { s_state = ENG_PAUSED; s_draining = 0; }
            return;
        }
        pump();
    }
}
