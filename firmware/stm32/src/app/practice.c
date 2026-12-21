/* practice.c -- shadowing practice state machine. See practice.h for the
 * flow and docs/user_manual.md section 3 for what the user sees. */
/*
 * This file is the glue around the practice algorithms; it does no signal
 * processing itself. One attempt goes:
 *
 *   PREPARE   pause, choose the phrase, wait for the BT voice link (SCO)
 *   LISTEN    play the phrase; the audio engine "taps" its 16 kHz mono mix
 *             into feat_push(&s_ref_fs)  -> reference feature frames s_ref[]
 *   YOURTURN  beep + vibration, 350 ms pause
 *   RECORD    recorder.c records the mic until end_silence_ms of quiet;
 *             it feeds feat_push(&s_user_fs) -> user frames s_user[] and
 *             also writes a WAV (for "listen to yourself")
 *   ANALYZE   compare_run() (practice/compare.c: VAD, DTW, score, melody)
 *   RESULT    show it, log it to stats.csv, send it to the phone
 *
 * Audio is never stored for the comparison: only the 22-byte feature frames.
 *
 * Memory: s_ref (600 frames x 22 B = 13.2 KB) and s_user (850 x 22 B =
 * 18.7 KB) live in CCM. The DTW back-pointer workspace (16 KB) is borrowed
 * from the audio engine's time-stretch buffer during ANALYZE
 * (engine_scratch()), which is why the engine must be paused there.
 *
 * Everything runs from the main loop via practice_process(); the UI calls
 * the other practice_*() functions on button presses.
 */
#include "practice.h"
#include "app.h"
#include "settings.h"
#include "audio_engine.h"
#include "recorder.h"
#include "features.h"
#include "dtw.h"
#include "subtitle.h"
#include "wm8960.h"
#include "vibra.h"
#include "rtc.h"
#include "ff.h"
#include "remote_protocol.h"
#include "systime.h"
#include "debug.h"
#include "bt_module.h"
#include <stdio.h>
#include <string.h>

#define MAX_PHRASE_MS 12000u            /* = FEAT_MAX_REF frames */
/* Bluetooth: how long PREPARE waits for the headset's SCO (voice) link
 * before playing anyway. */
#define SCO_WAIT_MS   4000u

/* State. Times are ms in the lesson file. s_end_known = 0 means s_end is
 * only a guess (start + 12 s) until the pause detector or the end of
 * playback fixes it during LISTEN. s_t0 = millis() when the state began. */
static pr_state_t s_st;
static uint32_t   s_start, s_end, s_t0;
static int        s_end_known;
static char       s_file[128];
static char       s_attempt[64];
static AB_CCM feat_frame_t s_ref[FEAT_MAX_REF];
static AB_CCM feat_frame_t s_user[FEAT_MAX_USER];
/* words of the subtitle line and which were wrong (map_words()); CCM: the
 * CPU only reads them, no DMA */
static AB_CCM sub_words_t s_words;
static AB_CCM uint8_t     s_word_bad[SUB_MAX_WORDS];
static feat_stream_t s_ref_fs, s_user_fs;
static cmp_result_t  s_res;
static int           s_sel, s_err_cursor;
static phrase_src_t  s_src;
static pr_view_t     s_view;
static uint32_t      s_ab_a, s_ab_b;           /* A-B loop to restore after practice */
static int           s_ab_saved;

/* Screen title per state; indexed by pr_state_t, so keep the order in sync. */
static const char *const k_text[] = {
    "", "Get ready...", "Listen...", "Your turn!", "Speak now", "Checking...",
    "Result", "Original", "Your voice",
};

pr_state_t  practice_state(void)      { return s_st; }
const char *practice_state_text(void) { return k_text[s_st]; }
const cmp_result_t *practice_result(void) { return &s_res; }
int  practice_selected(void)          { return s_sel; }
const sub_words_t *practice_words(void) { return s_words.n ? &s_words : 0; }
uint8_t practice_word_bad(int k) { return k >= 0 && k < (int)s_words.n ? s_word_bad[k] : 0u; }

int practice_segment_words(int seg, int *first, int *last)
{
    *first = *last = -1;
    if (!s_words.n || seg < 0 || seg >= s_res.n_seg) return 0;
    const cmp_segment_t *g = &s_res.seg[seg];
    if (g->kind != CMP_MISMATCH && g->kind != CMP_MISSING) return 0;   /* EXTRA: no word */
    return sub_words_in_range(&s_words, s_start + g->ref_start_ms, s_start + g->ref_end_ms, first, last) > 0;
}

/*
 * Mark the words of the subtitle line that the wrong segments cover.
 * The line must lie inside the phrase (give or take 300 ms), so a phrase
 * that is only part of a line (A-B) or spans several lines falls back to
 * the timeline. Words without time tags are spread over the part of the
 * phrase where the original really speaks (ref_speech_start/ms from the
 * comparison's VAD), which is tighter than the subtitle times.
 */
static void map_words(void)
{
    s_words.n = 0;
    memset(s_word_bad, 0, sizeof s_word_bad);
    struct sub_s *subs = app_subtitles();
    if (!subs || !sub_active(subs) || s_res.status != CMP_OK) return;
    uint32_t sp_a = s_start + s_res.ref_speech_start_ms, sp_b = sp_a + s_res.ref_speech_ms;
    if (!sub_words(subs, sp_a + (sp_b - sp_a) / 2u, sp_a, sp_b, &s_words)) return;
    if (s_words.cue_start_ms + 300u < s_start || s_words.cue_end_ms > s_end + 300u) { s_words.n = 0; return; }
    for (int k = 0; k < s_res.n_seg; k++) {
        int f, l;
        if (!practice_segment_words(k, &f, &l)) continue;
        for (int w = f; w <= l; w++)
            if (s_word_bad[w] < s_res.seg[k].severity) s_word_bad[w] = s_res.seg[k].severity;
    }
}

/* "station, bank" -> buf: the wrong words, for the log and the alert */
static void bad_words_text(char *buf, uint32_t cap)
{
    uint32_t o = 0;
    buf[0] = 0;
    for (uint32_t k = 0; k < s_words.n && o + 1u < cap; k++) {
        if (!s_word_bad[k]) continue;
        int n = snprintf(buf + o, cap - o, "%s%.*s", o ? ", " : "", (int)s_words.w[k].len, s_words.text + s_words.w[k].off);
        if (n < 0) break;
        o += (uint32_t)n;
        if (o >= cap) { o = cap - 1u; break; }
    }
}
void practice_phrase(uint32_t *a, uint32_t *b) { *a = s_start; *b = s_end; }
phrase_src_t practice_phrase_source(void) { return s_src; }
pr_view_t    practice_view(void)          { return s_view; }

/* Result screen: switch words <-> melody view. Refused with a toast when no
 * melody was measured (too little voiced speech, or the check is off). */
void practice_toggle_view(void)
{
    if (s_st != PR_RESULT) return;
    if (!s_res.pitch_valid) { app_toast(g_set.pitch_feedback ? "Melody: too little voice" : "Melody check is off"); return; }
    s_view = s_view == PRV_WORDS ? PRV_MELODY : PRV_WORDS;
}

/* A subtitle line as a practice phrase: a little air before and after, so
 * the first consonant and the fading last vowel are not cut off. */
#define SUB_LEAD_MS  120u
#define SUB_TAIL_MS  200u
/* Set s_start/s_end from a subtitle cue (ms), capped to 12 s and to the
 * file length. Always returns 1. */
static int phrase_from_subtitle(uint32_t cue_a, uint32_t cue_b)
{
    s_start = cue_a > SUB_LEAD_MS ? cue_a - SUB_LEAD_MS : 0u;
    s_end = cue_b + SUB_TAIL_MS;
    if (s_end - s_start > MAX_PHRASE_MS) s_end = s_start + MAX_PHRASE_MS;
    if (engine_duration_ms() && s_end > engine_duration_ms()) s_end = engine_duration_ms();
    s_end_known = 1;
    s_src = PHRASE_SUBTITLE;
    return 1;
}

/* Choose the microphone: over Bluetooth the headset mic arrives via HFP, so
 * nothing to do; otherwise the codec's headset or on-board mic (AUTO = the
 * headset if a jack is plugged in) with the configured gain.
 * HINT: if attempts always score "No voice heard", check this choice and
 * mic_gain_db first (recorder.c logs the speech ms it heard at "stop"). */
static void select_mic(void)
{
    if (engine_route() == ROUTE_BT) return;                  /* mic comes from the headset over HFP */
    int headset = g_set.mic_source == MIC_HEADSET || (g_set.mic_source == MIC_AUTO && g_app.jack);
    wm8960_select_mic(headset ? WM_MIC_HEADSET : WM_MIC_ONBOARD);
    wm8960_set_mic_gain(g_set.mic_gain_db);
}

/* For a detected (PHRASE_AUTO) phrase starting at s_start: end it 50 ms
 * before the next phrase start that the pause detector has already seen,
 * looking at least 500 ms ahead (so the phrase is >= 0.5 s) and at most 12 s.
 * If none is known yet (that part of the file was never played), use
 * start + 12 s as a provisional end; LISTEN refines it on the next PH_END. */
static void find_end(void)
{
    uint32_t nx;
    if (engine_phrase_start_after(s_start + 500u, &nx) && nx - s_start <= MAX_PHRASE_MS) {
        s_end = nx > 50u ? nx - 50u : nx;
        s_end_known = 1;
    } else {
        s_end = s_start + MAX_PHRASE_MS;
        s_end_known = 0;
    }
    if (engine_duration_ms() && s_end > engine_duration_ms()) { s_end = engine_duration_ms(); s_end_known = 1; }
}

/* (Re)start an attempt on the current phrase: stop recording and playback,
 * detach the feature tap, clear the old result, go to PREPARE. */
static void go_prepare(void)
{
    uint32_t dummy;
    rec_stop();
    engine_pause();
    engine_set_ref_tap(0);
    (void)engine_phrase_event(&dummy);                       /* drop stale events */
    memset(&s_res, 0, sizeof s_res);
    s_words.n = 0;                                          /* no word marks from the last phrase */
    s_sel = -1;
    s_err_cursor = 0;
    s_st = PR_PREPARE;
    s_t0 = millis();
}

/* Common part of every practice start: route, mic, folders, screen. */
/* Voice mode switches the engine to 16 kHz (FEAT_FS), which is what the
 * feature tap needs: the engine only calls feat_push() at that rate. */
static void enter_practice(void)
{
    strncpy(s_file, engine_path(), sizeof s_file - 1u);
    /* An A-B loop would fight with engine_stop_at() (it jumps back to A at B),
     * so it is switched off while practising and restored afterwards. */
    s_ab_saved = engine_loop(&s_ab_a, &s_ab_b);
    engine_clear_loop();
    s_view = PRV_WORDS;
    if (engine_route() == ROUTE_BT) app_bt_set_mode(LINK_MODE_HFP);
    engine_set_voice_mode(1);
    select_mic();
    f_mkdir(AB_DIR);
    f_mkdir(AB_PRACTICE_DIR);
    g_app.screen = SCR_PRACTICE;
    static const char *const src[] = { "pause detector", "subtitle", "A-B", "review" };
    LOGI("practice", "phrase %lu..%lu ms from %s%s", (unsigned long)s_start, (unsigned long)s_end,
         src[s_src], s_end_known ? "" : " (end not known yet)");
    go_prepare();
}

/* PRACTICE button: choose the phrase at the current position, in order of
 * how exact the boundaries are (practice.h): A-B range, subtitle line,
 * detected phrase. */
void practice_start(void)
{
    if (!engine_path()[0]) { app_toast("Open a file first"); return; }
    uint32_t pos = engine_pos_ms(), a, b;
    sub_t *subs = app_subtitles();

    if (engine_loop(&a, &b) && b > a) {                      /* 1. the user's A-B range */
        if (b - a > MAX_PHRASE_MS) { app_toast("A-B too long (max 12 s)"); return; }
        s_start = a; s_end = b; s_end_known = 1; s_src = PHRASE_AB;
    } else if (subs && sub_cue_at(subs, pos, &a, &b)) {       /* 2. the subtitle line here */
        phrase_from_subtitle(a, b);
    } else if (subs && sub_prev_cue(subs, pos + 1u, &a, &b) && pos >= b && pos - b < 3000u) {
        /* The last line ended less than 3 s ago (measured from its END b, so
         * long lines work too; docs/practice_features.md). */
        phrase_from_subtitle(a, b);                          /*    (just after a line ended) */
    } else {                                                 /* 3. detected phrase */
        /* Last phrase start at or before the position; if the detector has
         * none (file just opened, or seeked), start 300 ms back. */
        if (!engine_phrase_start_before(pos, &s_start)) s_start = pos > 300u ? pos - 300u : 0u;
        find_end();
        s_src = PHRASE_AUTO;
    }
    enter_practice();
}

/* Practise an exact range [a, b) in ms (Review list, console `range`),
 * cut to 12 s. */
void practice_start_range(uint32_t a, uint32_t b, phrase_src_t src)
{
    if (!engine_path()[0] || b <= a) return;
    s_start = a;
    s_end = b - a > MAX_PHRASE_MS ? a + MAX_PHRASE_MS : b;
    s_end_known = 1;
    s_src = src;
    enter_practice();
}

/* Leave practice: undo everything enter_practice() changed (voice mode,
 * HFP, A-B loop), reopen the lesson if the user's WAV was playing, and park
 * the player at the end of the phrase so normal playback continues there. */
void practice_stop(void)
{
    if (s_st == PR_IDLE) return;
    rec_stop();
    engine_set_ref_tap(0);
    engine_stop_at(0);
    if (s_st == PR_REPLAY_USER) engine_open(s_file);
    engine_pause();
    engine_set_voice_mode(0);
    if (engine_route() == ROUTE_BT) app_bt_set_mode(LINK_MODE_A2DP);
    engine_seek_ms(s_end_known ? s_end : s_start);
    if (s_ab_saved) engine_set_loop(s_ab_a, s_ab_b);         /* give the A-B loop back */
    s_ab_saved = 0;
    s_st = PR_IDLE;
    g_app.screen = SCR_PLAYER;
}

/* Append one line per scored attempt to AB_STATS (stats.csv); the header is
 * written when the file is new. This log is the only input of the Review
 * list (practice/review.c), so keep the column order: review.c parses the
 * numbers from the right-hand end.
 * PITFALL: dates come from the RTC; with the clock not set, review "due
 * today" is meaningless. */
static void save_stats(void)
{
    FIL f;
    rtc_time_t t;
    rtc_get(&t);
    if (f_open(&f, AB_STATS, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;
    if (f_size(&f) == 0)
        f_printf(&f, "date,time,file,phrase_start_ms,phrase_len_ms,score,wrong_parts,speed_ratio_x100,playback_speed_x100,pitch_score\n");
    /* pitch_score: 0..100, or 255 when the melody was not measured. The Review
     * list (practice/review.c) reads this file back. */
    f_printf(&f, "%04u-%02u-%02u,%02u:%02u:%02u,%s,%lu,%lu,%u,%u,%u,%u,%u\n",
             t.year, t.month, t.day, t.hour, t.min, t.sec, s_file,
             (unsigned long)s_start, (unsigned long)(s_end - s_start), s_res.score, s_res.n_seg,
             (unsigned)(s_res.speed_ratio * 100.0f + 0.5f), (unsigned)(engine_speed() * 100.0f + 0.5f),
             s_res.pitch_valid ? s_res.pitch_score : 255u);
    f_close(&f);
}

/* Send the full result to the phone / watch app over BLE: an 'R' message
 * through the Bluetooth module's transparent GATT service (docs/ble_gatt.md,
 * tools/ble_remote). The last one is kept: an app that connects later asks
 * for it with 'H' (HELLO). 158 bytes -> a 321-character message, which the
 * module sends as several notifications; the app joins them up to ';'. */
static struct link_result s_last_r;
static uint8_t s_have_last_r;

void practice_send_last_result(void)
{
    if (s_have_last_r) bt_remote_send(MSG_RESULT, &s_last_r, sizeof s_last_r);
}

/* Pack s_res into the compact struct link_result (shared/remote_protocol.h)
 * and send it. Conversions: user speed = 100 / speed_ratio (1.4x longer
 * than the original -> "71" = 0.71x), times to 16-bit ms, timeline to 4-bit
 * cells, melody 64 -> 32 bins. */
static void send_result(void)
{
    struct link_result r;
    memset(&r, 0, sizeof r);
    r.status = s_res.status;
    r.score = s_res.score;
    r.n_seg = s_res.n_seg > LINK_RESULT_SEGS ? (uint8_t)LINK_RESULT_SEGS : s_res.n_seg;
    r.pitch_score = s_res.pitch_valid ? s_res.pitch_score : 255u;
    r.end_ref = s_res.end_ref;
    r.end_user = s_res.end_user;
    r.user_speed_x100 = (uint16_t)(s_res.speed_ratio > 0.01f ? 100.0f / s_res.speed_ratio + 0.5f : 100.0f);
    r.phrase_start_ms = s_start;
    r.phrase_len_ms = (uint16_t)(s_end - s_start > 65535u ? 65535u : s_end - s_start);
    for (unsigned b = 0; b < LINK_RESULT_BINS; b++)          /* two 4-bit bins per byte */
        r.timeline[b / 2u] |= (uint8_t)((s_res.timeline[b] & 0x0Fu) << ((b & 1u) * 4u));
    for (unsigned k = 0; k < r.n_seg; k++) {
        r.seg[k].ref_start_ms = (uint16_t)s_res.seg[k].ref_start_ms;
        r.seg[k].ref_end_ms = (uint16_t)s_res.seg[k].ref_end_ms;
        r.seg[k].kind = s_res.seg[k].kind;
        r.seg[k].severity = s_res.seg[k].severity;
    }
    /* 64 melody bins -> 32: take whichever of each pair has a value */
    for (unsigned b = 0; b < LINK_MELODY_BINS; b++) {
        int8_t r0 = s_res.melody_ref[2u * b], r1 = s_res.melody_ref[2u * b + 1u];
        int8_t u0 = s_res.melody_user[2u * b], u1 = s_res.melody_user[2u * b + 1u];
        r.melody_ref[b] = r0 != CMP_PITCH_NONE ? r0 : r1;
        r.melody_user[b] = u0 != CMP_PITCH_NONE ? u0 : u1;
    }
    s_last_r = r;
    s_have_last_r = 1;
    bt_remote_send(MSG_RESULT, &r, sizeof r);
}

/*
 * ANALYZE: run the comparison on the collected frames and report.
 * Strictness: setting sensitivity_x100 (50..200) -> cfg.sensitivity
 * 0.5..2.0, which divides compare.c's thresholds (higher = stricter).
 * Side effects: borrows the engine's buffer as DTW workspace (pauses the
 * engine; engine_play() rebuilds it later), updates session statistics,
 * appends to stats.csv, sends the result over BLE, enters PR_RESULT.
 */
static void analyse(void)
{
    cmp_config_t cfg = cmp_default_config;
    cfg.sensitivity = (float)g_set.sensitivity_x100 / 100.0f;
    uint32_t t = millis(), ws_bytes;
    void *ws = engine_scratch(&ws_bytes);                   /* engine is paused here */
    dtw_set_workspace(ws, ws_bytes);
    compare_run(s_ref, s_ref_fs.count, s_user, s_user_fs.count, &cfg, &s_res);
    if (!g_set.pitch_feedback) s_res.pitch_valid = 0;        /* melody check switched off */
    map_words();                                            /* which words were wrong */
    /* HINT: this log line is the first thing to look at for a bad score:
     * very few ref or user frames point at the tap/recorder (e.g. the
     * engine not at 16 kHz), a long analysis time at the DTW band size. */
    LOGI("practice", "compare: status %u score %u segs %u (%lu ms, ref %lu fr, user %lu fr)",
         s_res.status, s_res.score, s_res.n_seg, (unsigned long)(millis() - t),
         (unsigned long)s_ref_fs.count, (unsigned long)s_user_fs.count);

    if (s_res.status == CMP_NO_SPEECH_USER) {
        app_alert(ALERT_PRACTICE, VIB_ERROR, 0, "No voice heard - check mic");
    } else if (s_res.status == CMP_NO_SPEECH_REF) {
        app_alert(ALERT_PRACTICE, VIB_ERROR, 0, "No speech in this part");
    } else if (s_res.status == CMP_OK) {
        char msg[32];
        g_app.last_score = s_res.score;
        g_app.session_attempts++;
        g_app.total_attempts++;
        g_app.session_score_sum += s_res.score;
        g_app.practice_ms_today += s_end - s_start;
        /* "Pass" for the vibration and auto-next: score high enough AND no
         * wrong segment. review.c applies the same rule to the logged score
         * and wrong_parts columns, so keep the two in step. */
        int pass = s_res.score >= g_set.pass_score && s_res.n_seg == 0;
        /* Message priority: wrong parts, then a wrong sentence ending (only
         * if the melody was measured), then praise. */
        char bad[48];
        bad_words_text(bad, sizeof bad);
        if (bad[0]) LOGI("practice", "wrong words (%s): %s", s_words.n_exact ? "exact" : "estimated", bad);
        /* with subtitle words the alert (also sent to the watch) names them */
        if (s_res.n_seg && bad[0]) snprintf(msg, sizeof msg, "Score %u - check: %s", s_res.score, bad);
        else if (s_res.n_seg) snprintf(msg, sizeof msg, "Score %u - %u part%s to fix", s_res.score, s_res.n_seg, s_res.n_seg > 1 ? "s" : "");
        else if (s_res.pitch_valid && s_res.end_ref && s_res.end_user != s_res.end_ref)
                         snprintf(msg, sizeof msg, "Score %u - ending should %s", s_res.score, s_res.end_ref > 0 ? "rise" : "fall");
        else             snprintf(msg, sizeof msg, "Score %u - well done!", s_res.score);
        app_alert(ALERT_PRACTICE, pass ? VIB_SUCCESS : VIB_ERROR, s_res.score, msg);
        save_stats();
        s_sel = s_res.n_seg ? 0 : -1;                        /* preselect the first error */
    }
    send_result();
    s_st = PR_RESULT;
    s_t0 = millis();
}

/* The state machine; call on every main-loop pass. Each state does a little
 * work and returns, so the audio and the UI keep running. */
void practice_process(void)
{
    uint32_t now = millis(), ms;
    phrase_ev_t ev;

    switch (s_st) {
    case PR_PREPARE:
        /* Bluetooth: wait until the headset's voice link (SCO) is open */
        if (engine_route() == ROUTE_BT && g_app.bt_conn != BT_SCO_OPEN && now - s_t0 < SCO_WAIT_MS) break;
        /* Start the reference capture: from now on the engine passes its
         * 16 kHz mono output to feat_push(&s_ref_fs) while it plays. */
        feat_init(&s_ref_fs, s_ref, FEAT_MAX_REF);
        engine_seek_ms(s_start);
        engine_set_ref_tap(&s_ref_fs);
        engine_stop_at(s_end);
        engine_play();
        s_st = PR_LISTEN;
        break;

    case PR_LISTEN:
        /* End not known yet (detected phrase in a part never played before):
         * take the first end-of-phrase event at least 0.5 s in. */
        ev = engine_phrase_event(&ms);
        if (ev == PH_END && !s_end_known && ms > s_start + 500u) {
            s_end = ms;
            s_end_known = 1;
            engine_stop_at(ms);
        }
        if (engine_state() == ENG_PAUSED || engine_state() == ENG_ENDED) {
            engine_set_ref_tap(0);
            if (!s_end_known) { s_end = engine_pos_ms(); s_end_known = 1; }
            if (g_set.beep) engine_beep(880, 120);
            vibra_play(VIB_DOUBLE);
            s_st = PR_YOURTURN;
            s_t0 = now;
        }
        break;

    case PR_YOURTURN:
        if (now - s_t0 < 350u) break;                       /* let the beep finish */
        /* keep_attempts = 1: a new numbered WAV per attempt (for tuning with
         * abtool on a PC); otherwise ATTEMPT.WAV is overwritten each time. */
        if (g_set.keep_attempts) snprintf(s_attempt, sizeof s_attempt, AB_PRACTICE_DIR "/A%05lu.WAV", (unsigned long)g_app.total_attempts);
        else                     snprintf(s_attempt, sizeof s_attempt, AB_PRACTICE_DIR "/ATTEMPT.WAV");
        feat_init(&s_user_fs, s_user, FEAT_MAX_USER);
        /* Record at most 850 frames x 20 ms = 17 s; stop after
         * end_silence_ms (default 1200 ms) of quiet once speech was heard.
         * HINT: learners who pause mid-sentence get cut off; raise
         * end_silence_ms rather than touching the VAD. */
        rec_start(s_attempt, &s_user_fs, FEAT_MAX_USER * FEAT_MS_PER_FRAME, g_set.end_silence_ms, 1);
        s_st = PR_RECORD;
        break;

    case PR_RECORD:
        rec_process();                                      /* mic -> WAV + features */
        if (!rec_active()) { s_st = PR_ANALYZE; }
        break;

    case PR_ANALYZE:
        analyse();
        break;

    case PR_RESULT:
        /* Optional hands-free mode: after a clean pass, wait 2.5 s for the
         * user to read the result, then go on to the next phrase. */
        if (g_set.practice_auto_next && s_res.status == CMP_OK && s_res.n_seg == 0 &&
            s_res.score >= g_set.pass_score && now - s_t0 > 2500u)
            practice_next_phrase();
        break;

    case PR_REPLAY_REF:
        if (engine_state() != ENG_PLAYING) s_st = PR_RESULT;
        break;

    case PR_REPLAY_USER:
        if (engine_state() != ENG_PLAYING) {
            engine_open(s_file);                            /* back to the lesson file */
            engine_seek_ms(s_start);
            s_st = PR_RESULT;
        }
        break;

    default:
        break;
    }
}

/* Move the selection through the wrong segments (wraps around). */
void practice_select(int d)
{
    if (s_st != PR_RESULT || !s_res.n_seg) return;
    s_sel = (s_sel + d + s_res.n_seg) % s_res.n_seg;
}

void practice_retry(void)
{
    if (s_st == PR_IDLE) return;
    go_prepare();
}

/* NEXT during practice: the next subtitle line if there are subtitles (not
 * for an A-B range), else the phrase after the current one. The lookup
 * starts at s_start + SUB_LEAD_MS, i.e. at the current line's own start, so
 * "next" is the line after it. */
void practice_next_phrase(void)
{
    if (s_st == PR_IDLE) return;
    sub_t *subs = app_subtitles();
    uint32_t a, b;
    if (subs && s_src != PHRASE_AB && sub_next_cue(subs, s_start + SUB_LEAD_MS, &a, &b)) {
        phrase_from_subtitle(a, b);                          /* next subtitle line */
        go_prepare();
        return;
    }
    s_src = PHRASE_AUTO;
    s_start = s_end_known ? s_end : s_start + MAX_PHRASE_MS;
    if (engine_duration_ms() && s_start + 300u >= engine_duration_ms()) { app_toast("End of file"); practice_stop(); return; }
    find_end();
    go_prepare();
}

/* PREV during practice: the previous subtitle line, or the last detected
 * phrase start at least 400 ms before the current start (so it does not
 * find the current phrase again). */
void practice_prev_phrase(void)
{
    if (s_st == PR_IDLE) return;
    uint32_t p, a, b;
    sub_t *subs = app_subtitles();
    if (subs && s_src != PHRASE_AB && sub_prev_cue(subs, s_start + SUB_LEAD_MS, &a, &b)) {
        phrase_from_subtitle(a, b);                          /* previous subtitle line */
        go_prepare();
        return;
    }
    s_src = PHRASE_AUTO;
    if (s_start > 400u && engine_phrase_start_before(s_start - 400u, &p)) {
        s_start = p;
        find_end();
        go_prepare();
    } else {
        app_toast("No earlier phrase known");
    }
}

/* Play [a, b) ms of the lesson without capturing features, then return to
 * RESULT (PR_REPLAY_REF / _USER watch for the end). */
static void play_range(uint32_t a, uint32_t b, pr_state_t st)
{
    engine_set_ref_tap(0);
    engine_seek_ms(a);
    engine_stop_at(b);
    engine_play();
    s_st = st;
}

void practice_replay_ref(void)
{
    if (s_st != PR_RESULT && s_st != PR_REPLAY_REF) return;
    play_range(s_start, s_end, PR_REPLAY_REF);
}

/* Replay the selected wrong part of the ORIGINAL, with 200 ms of context on
 * each side (not before the phrase start). Segment times are relative to
 * the phrase, hence s_start + ... */
void practice_replay_segment(void)
{
    if (s_st != PR_RESULT || s_sel < 0 || s_sel >= s_res.n_seg) { practice_replay_ref(); return; }
    const cmp_segment_t *g = &s_res.seg[s_sel];
    uint32_t a = s_start + g->ref_start_ms, b = s_start + g->ref_end_ms;
    play_range(a > s_start + 200u ? a - 200u : s_start, b + 200u, PR_REPLAY_REF);
}

/* One-button review of the errors: each call plays the next wrong part,
 * cycling; with no errors, the whole phrase. */
void practice_replay_next_error(void)
{
    if (s_st != PR_RESULT) return;
    if (!s_res.n_seg) { practice_replay_ref(); return; }
    s_sel = s_err_cursor++ % s_res.n_seg;
    practice_replay_segment();
}

/* Play the user's own attempt (the WAV written during RECORD): the selected
 * wrong part +-200 ms (user-side times from compare.c), or all of it. The
 * engine has to open the WAV instead of the lesson; PR_REPLAY_USER reopens
 * the lesson when it is done. */
void practice_listen_self(void)
{
    if (s_st != PR_RESULT || !s_attempt[0]) return;
    if (engine_open(s_attempt) != 0) { app_toast("Attempt not saved"); return; }
    if (s_sel >= 0 && s_sel < s_res.n_seg) {
        const cmp_segment_t *g = &s_res.seg[s_sel];
        engine_seek_ms(g->user_start_ms > 200u ? g->user_start_ms - 200u : 0u);
        engine_stop_at(g->user_end_ms + 200u);
    }
    engine_play();
    s_st = PR_REPLAY_USER;
}
