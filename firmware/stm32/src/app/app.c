/*
 * app.c -- main application: initialisation, input handling, Bluetooth events,
 * battery / power, smartwatch status. Drawing is in ui.c, practice in practice.c.
 *
 * Every input path ends in app_remote(RC_xxx, arg) or in a screen-specific
 * handler, so a feature behaves the same from the device buttons, the wired
 * or Bluetooth headset button, the smartwatch, and the debug console.
 * The button map is documented in docs/user_manual.md.
 *
 * Context: everything here runs in the main loop (main() -> app_loop()),
 * except the two tiny EXTI wake-up handlers. No function may block for long:
 * the audio output FIFO lasts only ~40 ms (docs/architecture.md section 3).
 * The only deliberate blocking code is the power-off path, which runs after
 * audio has been stopped.
 *
 * Data flow of one input:
 *   GPIO / ADC / BT event -> click_update() (click.c) -> on_button()
 *     -> lock check -> headset map | on_player_button | on_practice_button
 *        | ui_list_button (menus) -> app_remote(RC_xxx) or a direct action.
 *   Smartwatch/phone (BLE) and console commands call app_remote() directly.
 *
 * State lives in g_app (app.h, volatile UI/runtime state) and g_set
 * (settings.h, persisted to config.ini). Anything that changes g_set must call
 * settings_changed() so settings_autosave() writes it later.
 *
 * HINT: to add a new action available everywhere, add an RC_xxx command
 *       (shared/remote_protocol.h), handle it in app_remote(), then map a
 *       button to it in on_player_button()/on_practice_button() and/or add a
 *       console command (console.c). See docs/architecture.md section 9.
 */
#include "app.h"
#include "ui.h"
#include "console.h"
#include "settings.h"
#include "files.h"
#include "practice.h"
#include "vibtimer.h"
#include "click.h"
#include "audio_engine.h"
#include "recorder.h"
#include "board.h"
#include "gpio.h"
#include "systime.h"
#include "clock.h"
#include "debug.h"
#include "periph.h"
#include "rtc.h"
#include "i2c.h"
#include "i2s_audio.h"
#include "bt_module.h"
#include "sdcard.h"
#include "wm8960.h"
#include "oled.h"
#include "vibra.h"
#include "ff.h"
#include "subtitle.h"
#include "usb_otg.h"
#include "usb_msc.h"
#include "usb_port.h"
#include "usb_hid.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

app_t g_app;

/* ------------------------------------------------------------------ inputs */
/* Input ids. IN_PLAY..IN_ENC are GPIO buttons (index into k_btn_pins, order
 * must match); IN_HEADSET (wired, ADC) and IN_BTKEY (Bluetooth headset) are
 * virtual buttons fed by poll_headset_button() and on_bt_event().
 * HINT: k_btn_pins is sized IN_ENC + 1 and the GPIO loops run i <= IN_ENC,
 *       so a new GPIO button must be inserted before IN_ENC, with its pin
 *       at the same position in k_btn_pins. */
enum { IN_PLAY, IN_PREV, IN_NEXT, IN_PRACTICE, IN_MENU, IN_BT, IN_ENC, IN_HEADSET, IN_BTKEY, IN_COUNT };
typedef struct { GPIO_TypeDef *port; uint32_t pin; } pin_t;
static const pin_t k_btn_pins[IN_ENC + 1] = {
    { PIN_BTN_PLAY }, { PIN_BTN_PREV }, { PIN_BTN_NEXT }, { PIN_BTN_PRACTICE },
    { PIN_BTN_MENU }, { PIN_BTN_BT }, { PIN_ENC_SW },
};
static click_t  s_click[IN_COUNT];      /* one click detector per input */
static int      s_hs_pressed, s_hs_no_mic;  /* wired headset: button level, "no mic" latch */
static uint32_t s_hs_low_since;         /* millis() when the mic line went low, 0 = not low */
static int      s_btkey_down;           /* virtual BT headset key level */
static uint32_t s_btkey_t;              /* millis() of the last BT key down report */
static int      s_power_hold;           /* CLICK_REPEAT count while PLAY is held */

/* Subtitles of the open file. Lives in SRAM (sub_t holds a FatFs FIL and a
 * 4 KB cue index); indexed a little at a time by sub_process() in app_loop. */
static sub_t    s_sub;
static uint8_t  s_sub_warned;           /* "too many lines" shown once per file */

/* Gap mode state, see gap_process() */
static int      s_gap;                  /* 1 = pausing so the user can repeat */
static uint32_t s_gap_until, s_gap_total, s_sub_end, s_sub_len;

/* USB drive (see "USB drive" below) */
static uint8_t  s_usb_mode;             /* 1 = the computer owns the SD card */
static uint8_t  s_usb_hold;             /* left by eject / MENU hold: stay off until the cable is unplugged */
static uint32_t s_usb_seen_ms;          /* last time the computer had us configured */
static void usb_screen_button(int in, click_event_t e);

/* ---------------------------------------------------------------- helpers */
/* Short message overlaid on the screen for 1.8 s (ui.c draws it while
 * millis() < toast_until) and echoed to the log. Text longer than the
 * toast buffer (27 chars) is cut. A new toast replaces the current one. */
void app_toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_app.toast, sizeof g_app.toast, fmt, ap);
    va_end(ap);
    g_app.toast_until = millis() + 1800u;
    LOGI("ui", "%s", g_app.toast);
}

/* Vibrate with 'pattern', show 'text' as a toast and, if kind != 0, send an
 * ALERT message to the phone/watch over BLE (MSG_ALERT, remote_protocol.h).
 * value: number shown by the watch (e.g. battery %, minutes left). */
void app_alert(uint8_t kind, uint8_t pattern, uint16_t value, const char *text)
{
    struct link_alert a;
    memset(&a, 0, sizeof a);
    a.kind = kind;
    a.pattern = pattern;
    a.value = value;
    strncpy(a.text, text, sizeof a.text - 1u);
    vibra_play((vib_pattern_t)pattern);
    app_toast("%s", text);
    if (kind) bt_remote_send(MSG_ALERT, &a, sizeof a);          /* kind 0 = local notice only */
}

/* Remember file + position in g_set for "resume" after power-on. Only marks
 * the settings dirty; settings_autosave() writes the card later, so calling
 * this often (every 1 s while playing) costs no SD writes by itself. */
static void save_position(void)
{
    if (!engine_path()[0]) return;
    strncpy(g_set.last_file, engine_path(), sizeof g_set.last_file - 1u);
    g_set.last_pos_ms = engine_pos_ms();
    settings_changed();
}

/*
 * Open an audio file for playback (from the file browser, NEXT/PREV file,
 * bookmarks, resume at boot, ...).
 *   path    : full path on the SD card
 *   pos_ms  : start position (0 = beginning)
 *   autoplay: 1 = start playing at once, 0 = open paused
 * Side effects: stops practice, reopens subtitles (same base name, see
 * audio/subtitle.c), resets gap mode and A-B repeat, applies the speed
 * setting, updates the resume position.
 */
void app_open_file(const char *path, uint32_t pos_ms, int autoplay)
{
    if (s_usb_mode) { app_toast("USB drive: eject first"); return; }   /* the card is the computer's */
    if (practice_state() != PR_IDLE) practice_stop();
    if (engine_open(path) != 0) { app_toast("Cannot play this file"); return; }
    sub_close(&s_sub);
    /* sub_open only starts the index; sub_process() in app_loop finishes it */
    if (sub_open(&s_sub, path) == 0) LOGI("app", "subtitles found for %s", files_basename(path));
    s_gap = 0;
    s_sub_end = 0;
    s_sub_warned = 0;
    engine_set_speed((float)g_set.speed_x100 / 100.0f);
    if (pos_ms) engine_seek_ms(pos_ms);
    g_app.ab_stage = 0;
    if (autoplay) engine_play();
    save_position();
}

/* Subtitles to use for navigation/display, or 0 if turned off in settings,
 * not found, or still empty. */
struct sub_s *app_subtitles(void)
{
    return (g_set.subtitles && sub_active(&s_sub) && sub_count(&s_sub)) ? &s_sub : 0;
}

/* ------------------------------------------------------------- gap mode --
 * "Listen - pause - repeat" without touching a button (picture:
 * docs/images/gap_mode.svg). After every phrase the player pauses for
 *     pause = phrase length x gap_percent / 100 + 0.5 s
 * so there is time to repeat the phrase aloud (shadowing), then continues.
 *
 * Where does a phrase end?
 *   - with subtitles: exactly at the end time of the subtitle line;
 *   - otherwise: when the pause detector reports PH_END (300 ms of quiet
 *     after speech, practice/vad.c). That is ~300 ms late, which is fine:
 *     the speaker has just stopped anyway.
 * The countdown is drawn on the player screen. PLAY skips the rest of the
 * pause; PREV/NEXT jump and play at once. */
int      app_gap_active(void)       { return s_gap; }
uint32_t app_gap_total_ms(void)     { return s_gap_total; }
uint32_t app_gap_remaining_ms(void)
{
    int32_t r = (int32_t)(s_gap_until - millis());
    return s_gap && r > 0 ? (uint32_t)r : 0u;
}

/* Pause playback for a time proportional to the phrase just heard.
 * Example: 3 s phrase, gap_percent 100 -> 3.5 s pause. Clamped to 1..20 s. */
static void gap_start(uint32_t phrase_ms, uint32_t now)
{
    uint32_t pause = phrase_ms * g_set.gap_percent / 100u + 500u;
    pause = pause < 1000u ? 1000u : pause > 20000u ? 20000u : pause;
    engine_pause();
    s_gap = 1;
    s_gap_total = pause;
    s_gap_until = now + pause;
    vibra_play(VIB_TICK);                                   /* "your turn" for the pocket */
}

/* Called every main-loop pass. Two states:
 *   s_gap = 1 : waiting; resume when the pause has elapsed (or give up if
 *               the user stopped, started practice or recording).
 *   s_gap = 0 : playing; watch for the end of a phrase and call gap_start(). */
static void gap_process(uint32_t now)
{
    if (s_gap) {
        /* stop waiting if something else took over */
        if (!g_set.gap_mode || practice_state() != PR_IDLE || rec_active() ||
            engine_state() == ENG_STOPPED || engine_state() == ENG_ENDED) { s_gap = 0; return; }
        if ((int32_t)(now - s_gap_until) >= 0) { s_gap = 0; engine_play(); }
        return;
    }
    if (!g_set.gap_mode || practice_state() != PR_IDLE || rec_active() || engine_state() != ENG_PLAYING) return;

    uint32_t pos = engine_pos_ms(), a, b, ms;
    struct sub_s *subs = app_subtitles();
    if (subs) {
        /* Remember the end of the line being played; pause when it is reached.
         * sub_cue_at() looks 300 ms ahead, so near the end of a line it may
         * already return the *next* line when two lines touch. Only accept a
         * line that has really started (a <= pos), or the pause after the
         * current line would be skipped. */
        if (sub_cue_at(subs, pos, &a, &b) && a <= pos && b != s_sub_end && pos < b) { s_sub_end = b; s_sub_len = b - a; }
        if (s_sub_end && pos >= s_sub_end) { s_sub_end = 0; gap_start(s_sub_len, now); }
        return;
    }
    /* No subtitles: use the live pause detector. ms = position of the phrase
     * end; the phrase start is the last detected start before it (100 ms
     * margin). If none is known, assume the phrase was 2 s long. */
    if (engine_phrase_event(&ms) == PH_END) {
        uint32_t start = 0;
        if (!engine_phrase_start_before(ms > 100u ? ms - 100u : 0u, &start) || start >= ms) start = ms > 2000u ? ms - 2000u : 0u;
        gap_start(ms - start, now);
    }
}

static void set_gap_mode(int on)
{
    uint32_t stale;
    g_set.gap_mode = (uint8_t)(on != 0);
    settings_changed();
    s_gap = 0;
    s_sub_end = 0;
    (void)engine_phrase_event(&stale);                      /* an old PH_END must not pause at once */
    app_toast(on ? "Gap mode: pause to repeat" : "Gap mode off");
}

/* Open the next (dir = +1) or previous (-1) audio file of the current folder
 * listing, or a random one in shuffle mode, and start playing it.
 * Wraps around in REPEAT_ALL mode, or when the current file is not in the
 * listing (i < 0, e.g. the browser shows another folder). */
static void open_neighbour(int dir)
{
    int i = files_index_of(engine_path());
    int wrap = g_set.repeat_mode == REPEAT_ALL;
    int j = g_set.repeat_mode == REPEAT_SHUFFLE ? files_random_audio() : files_next_audio(i, dir, wrap || i < 0);
    char p[128];
    if (j < 0 || files_path((uint32_t)j, p, sizeof p) != 0) { app_toast(dir > 0 ? "Last file" : "First file"); return; }
    app_open_file(p, 0, 1);
    app_toast("%s", files_get((uint32_t)j)->show);
}

/* Speed in percent (100 = normal). The time-stretch range is 0.5x..2.0x,
 * so the value is clamped to 50..200. Pitch is unchanged (WSOLA). */
static void set_speed(int x100)
{
    x100 = x100 < 50 ? 50 : x100 > 200 ? 200 : x100;
    g_set.speed_x100 = (uint16_t)x100;
    engine_set_speed((float)x100 / 100.0f);
    settings_changed();
    app_toast("Speed %d.%02dx", x100 / 100, x100 % 100);
}

static void set_volume(int pct)
{
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    g_set.volume = (uint8_t)pct;
    engine_set_volume((uint32_t)pct);
    settings_changed();
    app_toast("Volume %d%%", pct);
}

/* Append "path,pos_ms,YYYY-MM-DD HH:MM" to the bookmarks file (AB_BOOKMARKS).
 * The SD write blocks for a few ms; acceptable for a rare user action.
 * The Bookmarks screen (ui.c) reads the same format back. */
static void add_bookmark(void)
{
    FIL f;
    rtc_time_t t;
    if (!engine_path()[0]) return;
    rtc_get(&t);
    if (f_open(&f, AB_BOOKMARKS, FA_WRITE | FA_OPEN_APPEND) != FR_OK) { app_toast("Card error"); return; }
    uint32_t ms = engine_pos_ms();
    f_printf(&f, "%s,%lu,%04u-%02u-%02u %02u:%02u\n", engine_path(), (unsigned long)ms, t.year, t.month, t.day, t.hour, t.min);
    f_close(&f);
    vibra_play(VIB_SHORT);
    app_toast("Bookmark %lu:%02lu", (unsigned long)(ms / 60000u), (unsigned long)(ms / 1000u % 60u));
}

/* A-B repeat, one button, three presses:
 *   stage 0 -> 1 : mark A at the current position
 *   stage 1 -> 2 : mark B (only if at least 300 ms after A) and loop A..B
 *   otherwise    : clear the loop (also when B would be too close to A) */
static void ab_repeat(void)
{
    uint32_t pos = engine_pos_ms();
    if (g_app.ab_stage == 0) { g_app.ab_a = pos; g_app.ab_stage = 1; app_toast("A set - press again for B"); }
    else if (g_app.ab_stage == 1 && pos > g_app.ab_a + 300u) {
        engine_set_loop(g_app.ab_a, pos); g_app.ab_stage = 2; engine_seek_ms(g_app.ab_a); app_toast("Repeating A-B");
    } else { engine_clear_loop(); g_app.ab_stage = 0; app_toast("A-B off"); }
}

/*
 * Start or stop a voice memo (mic -> WAV on the SD card).
 * Start: pause playback, switch a Bluetooth headset to HFP (its mic only
 * works in voice mode), set the engine to voice mode (16 kHz), record to
 * AB_REC_DIR/MMDD_HHMMSS.WAV for at most 1 hour, show SCR_RECORD.
 * Stop: only when on SCR_RECORD; restores music mode and the player screen.
 * Not available during practice (the recorder is busy there).
 */
static void voice_memo_toggle(void)
{
    static char path[48];                   /* static: needed again at stop */
    if (rec_active() && g_app.screen == SCR_RECORD) {
        rec_stop();
        engine_set_voice_mode(0);
        g_app.screen = SCR_PLAYER;
        app_toast("Saved %s", files_basename(path));
        return;
    }
    if (practice_state() != PR_IDLE) return;
    rtc_time_t t;
    rtc_get(&t);
    f_mkdir(AB_REC_DIR);
    /* MMDD_HHMMSS.WAV: seconds included, so two memos started in the same
     * minute no longer overwrite each other (long names are enabled in FatFs) */
    snprintf(path, sizeof path, AB_REC_DIR "/%02u%02u_%02u%02u%02u.WAV", t.month, t.day, t.hour, t.min, t.sec);
    engine_pause();
    if (engine_route() == ROUTE_BT) app_bt_set_mode(LINK_MODE_HFP);
    engine_set_voice_mode(1);
    if (rec_start(path, 0, 60u * 60u * 1000u, 0, 0) != 0) {
        /* file could not be created (card full, write-protected, removed):
         * a memo without a file is useless, so undo and tell the user */
        rec_stop();
        engine_set_voice_mode(0);
        app_toast("Cannot create file");
        return;
    }
    g_app.screen = SCR_RECORD;
}

/* ------------------------------------------------------- central actions */
/*
 * The one entry point for user actions, whatever their source: buttons,
 * headset keys, smartwatch/phone (BT_EVT_REMOTE_CMD), console.
 *   cmd : RC_xxx (shared/remote_protocol.h)
 *   arg : command argument (speed x100, volume %, minutes, seconds, ...)
 * The meaning of PLAY/STOP/NEXT/PREV depends on the current mode
 * (practice, recording, gap pause, normal playback). Main loop only.
 * Also counts as user activity for the auto-off timer.
 *
 * HINT: new remote command = new case here. Keep the handler short (no
 *       blocking SD work); a watch can send commands in quick bursts.
 */
void app_remote(uint8_t cmd, int16_t arg)
{
    g_app.last_input_ms = millis();
    /* USB drive mode: only commands that do not touch the card */
    if (s_usb_mode && cmd != RC_VIB_TIMER && cmd != RC_VOLUME_SET && cmd != RC_SPEED_SET &&
        cmd != RC_SPEED_UP && cmd != RC_SPEED_DOWN) {
        app_toast("USB drive: eject first");
        return;
    }
    int practising = practice_state() != PR_IDLE;
    uint32_t p;

    switch (cmd) {
    case RC_PLAY_PAUSE:
        if (practising) {
            if (practice_state() == PR_LISTEN) engine_pause();          /* skip to "your turn" */
            else if (practice_state() == PR_RESULT) practice_retry();
            break;
        }
        if (rec_active()) { voice_memo_toggle(); break; }
        if (s_gap) { s_gap = 0; engine_play(); break; }      /* skip the rest of the gap */
        if (!engine_path()[0]) {                     /* nothing open yet: play the first file */
            int i = files_first_audio();
            char path[128];
            if (i < 0 || files_path((uint32_t)i, path, sizeof path)) { app_toast("No audio files"); break; }
            app_open_file(path, 0, 1);
            break;
        }
        engine_toggle();
        save_position();
        break;
    case RC_STOP:
        if (practising) { practice_stop(); app_toast("Practice ended"); break; }
        if (rec_active()) { voice_memo_toggle(); break; }
        engine_stop();
        vibra_play(VIB_DOUBLE);
        app_toast("Stopped");
        save_position();
        break;
    case RC_NEXT: {
        if (practising) { practice_next_phrase(); break; }
        /* sentence by sentence: subtitle lines if there are any, else the
         * phrases found by the pause detector, else skip_s seconds */
        uint32_t a, b, pos = engine_pos_ms();
        struct sub_s *subs = app_subtitles();
        /* seek 120 ms before the cue so its first syllable is not clipped;
         * +300 ms skips the phrase that is starting right now */
        if (subs && sub_next_cue(subs, pos, &a, &b)) engine_seek_ms(a > 120u ? a - 120u : 0u);
        else if (engine_phrase_start_after(pos + 300u, &p)) engine_seek_ms(p);
        else engine_seek_rel((int32_t)g_set.skip_s * 1000);
        if (s_gap) { s_gap = 0; engine_play(); }
        s_sub_end = 0;
        break;
    }
    case RC_PREV: {
        if (practising) { practice_prev_phrase(); break; }
        /* like a CD player: the start of this line, or the previous one when
         * pressed again within 1.5 s */
        uint32_t a, b, pos = engine_pos_ms();
        struct sub_s *subs = app_subtitles();
        if (subs && sub_prev_cue(subs, pos > 1500u ? pos - 1500u : 0u, &a, &b)) engine_seek_ms(a > 120u ? a - 120u : 0u);
        /* >1.5 s into the phrase: back to its start; else the phrase before
         * (search from 1.9 s back so the current start is skipped) */
        else if (engine_phrase_start_before(pos, &p) && pos - p > 1500u) engine_seek_ms(p);
        else if (pos > 1900u && engine_phrase_start_before(pos - 1900u, &p)) engine_seek_ms(p);
        else engine_seek_rel(-(int32_t)g_set.skip_s * 1000);
        if (s_gap) { s_gap = 0; engine_play(); }
        s_sub_end = 0;
        break;
    }
    case RC_SPEED_SET:   set_speed(arg); break;
    case RC_SPEED_UP:    set_speed(g_set.speed_x100 + g_set.speed_step); break;
    case RC_SPEED_DOWN:  set_speed(g_set.speed_x100 - g_set.speed_step); break;
    case RC_VOLUME_SET:  set_volume(arg); break;
    case RC_AB_REPEAT:   ab_repeat(); break;
    case RC_PRACTICE:    if (practising) practice_stop(); else practice_start(); break;
    case RC_RECORD:      voice_memo_toggle(); break;
    case RC_VIB_TIMER:
        /* arg = minutes; keeps the last timer kind (alarm excluded, it has
         * no minutes), default interval */
        if (arg <= 0) { vt_stop(); app_toast("Timer off"); }
        else { vt_start(g_set.vib_mode && g_set.vib_mode != VT_ALARM ? (vt_mode_t)g_set.vib_mode : VT_INTERVAL, (uint16_t)arg); app_toast("Timer %d min", arg); }
        break;
    case RC_SEEK_REL:    engine_seek_rel((int32_t)arg * 1000); break;
    case RC_REPLAY_ERROR: if (practising) practice_replay_next_error(); break;
    case RC_BOOKMARK:    add_bookmark(); break;
    /* arg 0 = off, 1 = on, anything else = toggle */
    case RC_GAP_MODE:    set_gap_mode(arg == 0 ? 0 : arg == 1 ? 1 : !g_set.gap_mode); break;
    case RC_REVIEW:      if (practising) practice_stop(); ui_review_open(1); break;
    case RC_PITCH_VIEW:  if (practising) practice_toggle_view(); break;
    default: break;
    }
}

/* Switch the Bluetooth headset link between A2DP (music, no mic) and HFP
 * (voice, mic on, lower quality). If audio goes to Bluetooth, the engine is
 * re-routed too (HFP -> 16 kHz voice path, see docs/architecture.md 4). */
void app_bt_set_mode(uint8_t mode)
{
    bt_set_mode(mode);
    g_app.bt_mode = mode;
    if (engine_route() == ROUTE_BT) engine_set_route(ROUTE_BT, mode == LINK_MODE_HFP);
}

/* ------------------------------------------------------ button handling */
/* Button map on the player screen (docs/user_manual.md has the user view).
 * HINT: keep docs/user_manual.md in sync when you change a mapping. */
static void on_player_button(int in, click_event_t e)
{
    switch (in) {
    case IN_PLAY:
        if (e == CLICK_SINGLE) app_remote(RC_PLAY_PAUSE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_STOP, 0);
        else if (e == CLICK_TRIPLE) app_remote(RC_PRACTICE, 0);
        else if (e == CLICK_LONG) { s_power_hold = 0; app_toast("Hold to power off..."); }
        /* long_ms + 9 x repeat_ms (150 ms) = ~2 s total hold with default
         * settings -> power off */
        else if (e == CLICK_REPEAT && ++s_power_hold == 9) app_power_off();
        break;
    case IN_PREV:
        if (e == CLICK_SINGLE) app_remote(RC_PREV, 0);
        else if (e == CLICK_DOUBLE) open_neighbour(-1);
        else if (e == CLICK_LONG || e == CLICK_REPEAT) engine_seek_rel(-(int32_t)g_set.skip_s * 1000);
        break;
    case IN_NEXT:
        if (e == CLICK_SINGLE) app_remote(RC_NEXT, 0);
        else if (e == CLICK_DOUBLE) open_neighbour(+1);
        else if (e == CLICK_LONG || e == CLICK_REPEAT) engine_seek_rel((int32_t)g_set.skip_s * 1000);
        break;
    case IN_PRACTICE:
        if (e == CLICK_SINGLE) app_remote(RC_PRACTICE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_AB_REPEAT, 0);
        else if (e == CLICK_LONG) app_remote(RC_RECORD, 0);
        break;
    case IN_MENU:
        if (e == CLICK_SINGLE) { g_app.screen = SCR_MENU; g_app.sel = 0; g_app.top = 0; }
        else if (e == CLICK_DOUBLE) app_remote(RC_BOOKMARK, 0);
        break;
    case IN_BT:
        if (e == CLICK_SINGLE) { bt_connect_last(); g_app.screen = SCR_BT; app_toast("Connecting..."); }
        else if (e == CLICK_DOUBLE) {
            uint8_t m = g_app.bt_mode == LINK_MODE_HFP ? LINK_MODE_A2DP : LINK_MODE_HFP;
            app_bt_set_mode(m);
            app_toast(m == LINK_MODE_HFP ? "BT: voice (mic on)" : "BT: music quality");
        } else if (e == CLICK_LONG) { bt_pair(); g_app.screen = SCR_BT; app_toast("Pairing: put headset in pair mode"); }
        break;
    case IN_ENC:
        if (e == CLICK_SINGLE) { g_app.knob = g_app.knob == KNOB_SPEED ? KNOB_VOLUME : KNOB_SPEED; app_toast(g_app.knob == KNOB_SPEED ? "Knob: speed" : "Knob: volume"); }
        else if (e == CLICK_DOUBLE) set_speed(100);
        else if (e == CLICK_TRIPLE) set_gap_mode(!g_set.gap_mode);
        break;
    default: break;
    }
}

/* Button map on the practice screen (practice.c state machine). */
static void on_practice_button(int in, click_event_t e)
{
    switch (in) {
    case IN_PLAY:
        if (e == CLICK_SINGLE) app_remote(RC_PLAY_PAUSE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_STOP, 0);
        break;
    case IN_NEXT:     if (e == CLICK_SINGLE) practice_next_phrase(); break;
    case IN_PREV:
        if (e == CLICK_SINGLE) practice_replay_ref();
        else if (e == CLICK_DOUBLE) practice_prev_phrase();
        break;
    case IN_PRACTICE:
        if (e == CLICK_SINGLE) practice_replay_next_error();
        else if (e == CLICK_DOUBLE) practice_listen_self();
        else if (e == CLICK_LONG) app_remote(RC_STOP, 0);
        break;
    case IN_ENC:      if (e == CLICK_SINGLE) practice_replay_segment(); break;
    case IN_MENU:
        /* on the result: switch words <-> melody view; otherwise leave practice */
        if (e == CLICK_SINGLE) { if (practice_state() == PR_RESULT) practice_toggle_view(); else app_remote(RC_STOP, 0); }
        else if (e == CLICK_LONG) app_remote(RC_STOP, 0);
        break;
    default: break;
    }
}

/*
 * Dispatch one click event of input 'in'. Order of checks:
 *   1. ignore NONE/PRESS/LONG_RELEASE (no action is bound to them)
 *   2. long press on the knob toggles the button lock (works while locked)
 *   3. locked -> only a toast
 *   4. headset keys -> fixed simple map, independent of the screen
 *   5. per screen: practice, player, record, or a list/menu screen (ui.c)
 */
static void on_button(int in, click_event_t e)
{
    if (e == CLICK_NONE || e == CLICK_PRESS || e == CLICK_LONG_RELEASE) return;
    g_app.last_input_ms = millis();
    if (in == IN_ENC && e == CLICK_LONG) {
        g_app.locked = !g_app.locked;
        vibra_play(VIB_SHORT);
        app_toast(g_app.locked ? "Buttons locked" : "Unlocked");
        return;
    }
    if (g_app.locked) { app_toast("Locked: hold knob to unlock"); return; }
    if (e != CLICK_REPEAT) vibra_play(VIB_TICK);           /* haptic feedback, not on auto-repeat */
    if (g_app.screen == SCR_USB) { usb_screen_button(in, e); return; }

    /* headset buttons (wired or Bluetooth) always use the same simple map */
    if (in == IN_HEADSET || in == IN_BTKEY) {
        if (e == CLICK_SINGLE) app_remote(RC_PLAY_PAUSE, 0);
        else if (e == CLICK_DOUBLE) app_remote(RC_STOP, 0);
        else if (e == CLICK_TRIPLE) app_remote(RC_PRACTICE, 0);
        else if (e == CLICK_LONG) app_remote(practice_state() != PR_IDLE ? RC_REPLAY_ERROR : RC_NEXT, 0);
        return;
    }
    if (g_app.screen == SCR_PRACTICE) on_practice_button(in, e);
    else if (g_app.screen == SCR_PLAYER) on_player_button(in, e);
    else if (g_app.screen == SCR_RECORD) { if (in == IN_PLAY || in == IN_MENU || in == IN_PRACTICE) voice_memo_toggle(); }
    /* menus/lists: PLAY or knob = OK, MENU = back, NEXT/PREV = down/up,
     * PRACTICE = alternate action (screen-specific, see ui.c) */
    else ui_list_button(in == IN_PLAY || in == IN_ENC ? UI_KEY_OK : in == IN_MENU ? UI_KEY_BACK :
                        in == IN_NEXT ? UI_KEY_DOWN : in == IN_PREV ? UI_KEY_UP :
                        in == IN_PRACTICE ? UI_KEY_ALT : UI_KEY_NONE, e);
}

/* Rotary knob: d = detents turned since the last poll (+ clockwise, as
 * reported by encoder_delta()). Speed in speed_step units, volume in 5 %. */
static void on_encoder(int32_t d)
{
    if (!d) return;
    g_app.last_input_ms = millis();
    if (g_app.locked) return;
    if (g_app.screen == SCR_PLAYER) {
        if (g_app.knob == KNOB_SPEED) set_speed(g_set.speed_x100 + d * g_set.speed_step);
        else set_volume(g_set.volume + d * 5);
    } else if (g_app.screen == SCR_PRACTICE) {
        if (practice_state() == PR_RESULT) practice_select(d > 0 ? 1 : -1);
        else set_speed(g_set.speed_x100 + d * g_set.speed_step);       /* slow the reference down */
    } else {
        ui_list_encoder(d);
    }
}

/* ------------------------------------------- USB keyboard and mouse */
/*
 * A USB keyboard or mouse on an OTG adapter (drv/usb_port.c, usb_hid.c)
 * controls the player like the buttons and the knob do. Keys and mouse
 * buttons that stand for a device button run through their own click
 * detector, so click / double click / hold mean the same as on the device
 * (double click = stop, hold = power off / seek / record ...):
 *
 *   Space, Enter*, left mouse          PLAY      play/pause, double = stop
 *   Left / Right arrow*, mouse 4 / 5   PREV/NEXT phrase, hold = rewind / forward
 *   P, middle mouse                    PRACTICE  double = A-B, hold = record
 *   Esc*, Backspace*, M, right mouse   MENU      menu, double = bookmark
 *   B                                  BT        connect, hold = pair
 *   Tab                                knob push speed/volume knob; hold = lock
 *
 * Direct keys (act at once, repeat while held):
 *   Up / Down        speed +/- (player), move (menus), choose (practice result)
 *   mouse wheel      the knob: speed or volume (player), move / change (menus)
 *   + / -            volume (also the keypad keys)
 *   [ / ]            speed -/+          1  normal speed (1.00x)
 *   Shift+Left/Right rewind / forward skip_s seconds
 *   PageUp/PageDown  previous / next file      Home  back to the start
 *   S stop  R record  A A-B repeat  K bookmark  G gap mode
 * (*) in menus and lists: Enter = OK, Esc / Backspace = back, Left / Right
 *     = the knob (change a setting's value), so they act at once.
 * Full table with pictures: docs/usb_keyboard.md section 7.
 */
enum { HB_PLAY, HB_PREV, HB_NEXT, HB_PRACTICE, HB_MENU, HB_BT, HB_ENC, HB_COUNT };
static const uint8_t k_hb_in[HB_COUNT] = { IN_PLAY, IN_PREV, IN_NEXT, IN_PRACTICE, IN_MENU, IN_BT, IN_ENC };
static click_t  s_hid_click[HB_COUNT];
static uint8_t  s_hb_held[HB_COUNT];        /* keys / mouse buttons holding each virtual button */
static struct { uint8_t code, hb; } s_hheld[8];     /* which key (0x80 | n = mouse button n) holds which */
static hid_state_t s_hid_last;
static void apply_click_timing(void);
static usbp_role_t s_port_last;

static void hid_clicks_init(void)
{
    for (int i = 0; i < HB_COUNT; i++)
        click_init(&s_hid_click[i], i == HB_PREV || i == HB_NEXT || i == HB_MENU || i == HB_BT || i == HB_ENC ? 2 : 3);
    for (unsigned i = 0; i < sizeof s_hheld / sizeof s_hheld[0]; i++) s_hheld[i].code = 0;
    for (int i = 0; i < HB_COUNT; i++) s_hb_held[i] = 0;
}

static void hb_press(uint8_t code, int hb)
{
    for (unsigned i = 0; i < sizeof s_hheld / sizeof s_hheld[0]; i++) {
        if (!s_hheld[i].code) { s_hheld[i].code = code; s_hheld[i].hb = (uint8_t)hb; s_hb_held[hb]++; return; }
    }
}

static void hb_release(uint8_t code)
{
    for (unsigned i = 0; i < sizeof s_hheld / sizeof s_hheld[0]; i++) {
        if (s_hheld[i].code == code) {
            if (s_hb_held[s_hheld[i].hb]) s_hb_held[s_hheld[i].hb]--;
            s_hheld[i].code = 0;
        }
    }
}

/* menus and lists: everything except the player-like screens */
static int screen_is_list(void)
{
    return g_app.screen != SCR_PLAYER && g_app.screen != SCR_PRACTICE && g_app.screen != SCR_RECORD && g_app.screen != SCR_USB;
}

static void hid_key(uint8_t c, uint8_t mods, int repeat)
{
    int list = screen_is_list();
    int shift = (mods & HID_MOD_SHIFT) != 0;
    int hb = -1;
    /* keys that are a device button */
    switch (c) {
    case HID_KEY_SPACE:                                         hb = HB_PLAY; break;
    case HID_KEY_ENTER: case HID_KEY_KP_ENTER:                  hb = list ? -1 : HB_PLAY; break;
    case HID_KEY_LEFT:                                          hb = list || shift ? -1 : HB_PREV; break;
    case HID_KEY_RIGHT:                                         hb = list || shift ? -1 : HB_NEXT; break;
    case HID_KEY_ESC: case HID_KEY_BACKSPACE:                   hb = list ? -1 : HB_MENU; break;
    case HID_KEY_LETTER('m'):                                   hb = HB_MENU; break;
    case HID_KEY_LETTER('p'):                                   hb = HB_PRACTICE; break;
    case HID_KEY_LETTER('b'):                                   hb = HB_BT; break;
    case HID_KEY_TAB:                                           hb = HB_ENC; break;
    default: break;
    }
    if (hb >= 0) { if (!repeat) hb_press(c, hb); return; }   /* the click detector handles holding */

    /* direct keys */
    g_app.last_input_ms = millis();
    if (g_app.locked) { if (!repeat) app_toast("Locked: hold Tab or the knob"); return; }
    int up = c == HID_KEY_UP;
    switch (c) {
    case HID_KEY_UP: case HID_KEY_DOWN:
        if (list) ui_list_button(up ? UI_KEY_UP : UI_KEY_DOWN, CLICK_SINGLE);
        else if (g_app.screen == SCR_PRACTICE && practice_state() == PR_RESULT) on_encoder(up ? -1 : 1);
        else if (g_app.screen == SCR_PLAYER || g_app.screen == SCR_PRACTICE) set_speed(g_set.speed_x100 + (up ? 1 : -1) * g_set.speed_step);
        break;
    case HID_KEY_LEFT: case HID_KEY_RIGHT:
        if (list) on_encoder(c == HID_KEY_LEFT ? -1 : 1);       /* like turning the knob */
        else if (g_app.screen == SCR_PLAYER) engine_seek_rel((c == HID_KEY_LEFT ? -1 : 1) * (int32_t)g_set.skip_s * 1000);
        break;
    case HID_KEY_ENTER: case HID_KEY_KP_ENTER:
        if (!repeat) ui_list_button(UI_KEY_OK, CLICK_SINGLE);
        break;
    case HID_KEY_ESC: case HID_KEY_BACKSPACE:
        if (!repeat) ui_list_button(UI_KEY_BACK, CLICK_SINGLE);
        break;
    case HID_KEY_EQUAL: case HID_KEY_KP_PLUS:   set_volume(g_set.volume + 5); break;
    case HID_KEY_MINUS: case HID_KEY_KP_MINUS:  set_volume(g_set.volume - 5); break;
    case HID_KEY_LBRACKET: set_speed(g_set.speed_x100 - g_set.speed_step); break;
    case HID_KEY_RBRACKET: set_speed(g_set.speed_x100 + g_set.speed_step); break;
    default:
        if (repeat || list) break;                              /* the rest: player screens, once */
        if (c == HID_KEY_1) set_speed(100);
        else if (c == HID_KEY_PAGEUP) open_neighbour(-1);
        else if (c == HID_KEY_PAGEDOWN) open_neighbour(+1);
        else if (c == HID_KEY_HOME) engine_seek_ms(0);
        else if (c == HID_KEY_LETTER('s')) app_remote(RC_STOP, 0);
        else if (c == HID_KEY_LETTER('r')) app_remote(RC_RECORD, 0);
        else if (c == HID_KEY_LETTER('a')) app_remote(RC_AB_REPEAT, 0);
        else if (c == HID_KEY_LETTER('k')) app_remote(RC_BOOKMARK, 0);
        else if (c == HID_KEY_LETTER('g')) set_gap_mode(!g_set.gap_mode);
        break;
    }
}

static void on_hid_event(const hid_event_t *e)
{
    switch (e->type) {
    case HID_EV_KEY_DOWN:   hid_key(e->code, e->mods, 0); break;
    case HID_EV_KEY_REPEAT: hid_key(e->code, e->mods, 1); break;
    case HID_EV_KEY_UP:     hb_release(e->code); break;
    case HID_EV_BTN_DOWN: {
        static const int8_t k_mouse_hb[6] = { -1, HB_PLAY, HB_MENU, HB_PRACTICE, HB_PREV, HB_NEXT };
        if (e->code <= 5u && k_mouse_hb[e->code] >= 0) hb_press((uint8_t)(0x80u | e->code), k_mouse_hb[e->code]);
        break;
    }
    case HID_EV_BTN_UP:     hb_release((uint8_t)(0x80u | e->code)); break;
    case HID_EV_WHEEL:
        /* wheel up = +1: faster / louder on the player, up the list in menus */
        on_encoder(screen_is_list() ? -e->value : e->value);
        break;
    default: break;
    }
}

/* Every 2 ms from poll_inputs(): connect / fail messages, events, then the
 * click detectors of the virtual buttons. */
static void poll_usb_input(uint32_t now)
{
    usbp_role_t role = usb_port_role();
    if (role != s_port_last) {
        if (role == USBP_FAULT) app_toast("USB: too much current, 5 V off");
        s_port_last = role;
    }
    hid_state_t st = hid_state();
    if (st != s_hid_last) {
        if (st == HID_ST_READY)
            app_toast(hid_has_keyboard() && hid_has_mouse() ? "Keyboard + mouse ready" : hid_has_keyboard() ? "Keyboard ready" : "Mouse ready");
        else if (st == HID_ST_FAILED) app_toast("USB: %s", hid_error());
        else if (s_hid_last == HID_ST_READY) {
            app_toast("Keyboard / mouse removed");
            hid_clicks_init();                                  /* release all: no click from a vanished key */
            apply_click_timing();
        }
        LOGI("app", "usb input: state %d kbd %d mouse %d VID:PID %04X:%04X %s", st, hid_has_keyboard(), hid_has_mouse(),
             hid_vid(), hid_pid(), hid_error());
        s_hid_last = st;
    }
    hid_event_t e;
    for (int n = 0; n < 16 && hid_get_event(&e); n++) on_hid_event(&e);
    for (int i = 0; i < HB_COUNT; i++) on_button(k_hb_in[i], click_update(&s_hid_click[i], s_hb_held[i] > 0, now));
}

/* Wired 4-pole headset: pressing the button shorts the mic line to ground. */
/* Polled every 10 ms while a plug is inserted. A mic line that stays below
 * 200 mV for 5 s is not a button press but a plug without mic (3-pole) or
 * with the other pin order (OMTP): the input is then ignored until the line
 * goes high again or the plug is re-inserted. */
static void poll_headset_button(uint32_t now)
{
    int pressed = 0;
    if (g_app.jack) {
        uint32_t mv = adc_read_mv(ADC_CH_HS_BTN);
        pressed = mv < 200u;                            /* mic bias pulled to ~0 V */
        if (pressed) { if (!s_hs_low_since) s_hs_low_since = now; }
        else { s_hs_low_since = 0; s_hs_no_mic = 0; }
        if (s_hs_low_since && now - s_hs_low_since > 5000u && !s_hs_no_mic) {
            s_hs_no_mic = 1;                                /* 3-pole headphones / OMTP: no button */
            LOGI("app", "headset mic line low for 5 s: no mic/button, ignoring");
        }
        if (s_hs_no_mic) pressed = 0;
    }
    s_hs_pressed = pressed;
    on_button(IN_HEADSET, click_update(&s_click[IN_HEADSET], s_hs_pressed, now));
}

/* Copy the user's double-click and long-press times into every click
 * detector. Bluetooth headset keys reach us as state changes reported by the
 * module (docs/bt_module.md section 6), with up to ~0.2 s of radio delay that
 * differs from press to press: their double click gets 250 ms more. */
static uint16_t s_click_dbl_ms, s_click_long_ms;    /* values last applied */
static void apply_click_timing(void)
{
    for (int i = 0; i < IN_COUNT; i++) {
        s_click[i].double_ms = g_set.double_click_ms;
        s_click[i].long_ms = g_set.long_press_ms;
    }
    s_click[IN_BTKEY].double_ms = (uint16_t)(g_set.double_click_ms + 250u);
    for (int i = 0; i < HB_COUNT; i++) {
        s_hid_click[i].double_ms = g_set.double_click_ms;
        s_hid_click[i].long_ms = g_set.long_press_ms;
    }
    s_click_dbl_ms = g_set.double_click_ms;
    s_click_long_ms = g_set.long_press_ms;
}

/* Called every 2 ms from app_loop(). Buttons are active low (pull-up, the
 * button connects to GND), hence the '!'. The Bluetooth key has no reliable
 * release event, so it is released automatically 150 ms after the last
 * "down" report. */
static void poll_inputs(void)
{
    uint32_t now = millis();
    /* The timings can change at any time (Settings screen, console "set",
     * config edits): apply them here, so every path takes effect at once. */
    if (g_set.double_click_ms != s_click_dbl_ms || g_set.long_press_ms != s_click_long_ms) apply_click_timing();
    for (int i = 0; i <= IN_ENC; i++)
        on_button(i, click_update(&s_click[i], !gpio_read(k_btn_pins[i].port, k_btn_pins[i].pin), now));
    if (s_btkey_down && now - s_btkey_t > 150u) s_btkey_down = 0;    /* headset sent no release */
    on_button(IN_BTKEY, click_update(&s_click[IN_BTKEY], s_btkey_down, now));
    on_encoder(encoder_delta());
    poll_usb_input(now);
}

/* ------------------------------------------- Bluetooth module events */
static void push_watch_status(void);

/*
 * Callback given to bt_poll(): one event from the Bluetooth module driver
 * (drv/bt_module.c), already parsed. Runs in the main loop, not in the UART
 * interrupt, so it may call anything here.
 *   type : BT_EVT_xxx
 *   p,len: payload (a packed struct for STATE / REMOTE_CMD; always check len
 *          before memcpy, as done below)
 * HINT: to react to a new module event, add the BT_EVT_xxx in bt_module.h,
 *       emit it from on_line() in bt_module.c, and add a case here.
 */
static void on_bt_event(uint8_t type, const uint8_t *p, uint8_t len)
{
    switch (type) {
    case BT_EVT_READY:
        g_app.bt_ok = 1;
        if (g_set.bt_auto_connect && g_app.bt_conn < BT_CONNECTING) bt_connect_last();
        break;
    case BT_EVT_HELLO: {                                    /* phone app opened: send everything */
        uint8_t v[3] = { REMOTE_PROTOCOL_VERSION, FW_VERSION_MAJOR, FW_VERSION_MINOR };
        bt_remote_send(MSG_VERSION, v, sizeof v);
        push_watch_status();
        practice_send_last_result();
        break;
    }
    case BT_EVT_SCAN_DONE:
        if (len >= 1 && !p[0]) app_toast("No headset found");
        break;
    case BT_EVT_STATE: {
        struct link_bt_state s;
        if (len < sizeof s) break;
        memcpy(&s, p, sizeof s);
        uint8_t was = g_app.bt_conn;                        /* act only on transitions */
        g_app.bt_conn = s.conn;
        g_app.bt_codec = s.codec;
        memcpy(g_app.bt_peer, s.name, sizeof g_app.bt_peer - 1u);
        if (s.conn >= BT_CONNECTED && was < BT_CONNECTED) {
            engine_set_route(ROUTE_BT, g_app.bt_mode == LINK_MODE_HFP);
            if (g_app.bt_mode == LINK_MODE_OFF) app_bt_set_mode(LINK_MODE_A2DP);
            app_alert(0, VIB_SHORT, 0, "Headset connected");
        } else if (s.conn < BT_CONNECTED && was >= BT_CONNECTED) {
            engine_pause();                                 /* like a phone: never blast the speaker */
            engine_set_route(ROUTE_WIRED, 0);
            app_alert(0, VIB_DOUBLE, 0, "Headset disconnected");
        }
        break;
    }
    case BT_EVT_AVRC_KEY:
        /* p[0] = key, p[1] = 1 pressed / 0 released. PLAY/PAUSE go through
         * the click detector (single/double/triple); other keys act at once. */
        if (len < 2) break;
        if (p[0] == AVRC_KEY_PLAY || p[0] == AVRC_KEY_PAUSE) {
            if (p[1]) { s_btkey_down = 1; s_btkey_t = millis(); } else s_btkey_down = 0;
        } else if (p[1]) {
            if (p[0] == AVRC_KEY_STOP)          app_remote(RC_STOP, 0);
            else if (p[0] == AVRC_KEY_FORWARD)  app_remote(RC_NEXT, 0);
            else if (p[0] == AVRC_KEY_BACKWARD) app_remote(RC_PREV, 0);
            else if (p[0] == AVRC_KEY_FAST_FWD) app_remote(RC_SEEK_REL, (int16_t)g_set.skip_s);
            else if (p[0] == AVRC_KEY_REWIND)   app_remote(RC_SEEK_REL, (int16_t)-(int)g_set.skip_s);
            else if (p[0] == AVRC_KEY_VOL_UP)   set_volume(g_set.volume + 5);
            else if (p[0] == AVRC_KEY_VOL_DOWN) set_volume(g_set.volume - 5);
        }
        break;
    case BT_EVT_HFP_KEY:
        if (len < 1) break;
        /* In HFP mode the headset's main button sends answer/hang-up; treat
         * it as a press of the virtual key (auto-released in poll_inputs). */
        if (p[0] == HFP_KEY_ANSWER || p[0] == HFP_KEY_HANGUP) { s_btkey_down = 1; s_btkey_t = millis(); }
        else if (p[0] == HFP_KEY_REDIAL)    app_remote(RC_STOP, 0);         /* double press on most headsets */
        else if (p[0] == HFP_KEY_VOICE_REC) app_remote(RC_PRACTICE, 0);     /* long press */
        break;
    case BT_EVT_REMOTE_CMD: {
        struct link_remote_cmd c;
        if (len < sizeof c) break;
        memcpy(&c, p, sizeof c);
        LOGI("app", "watch command %u arg %d", c.cmd, c.arg);
        app_remote(c.cmd, c.arg);
        break;
    }
    case BT_EVT_BLE_STATE:
        if (len >= 1) { g_app.ble_connected = p[0]; app_toast(p[0] ? "Phone/watch connected" : "Phone/watch disconnected"); }
        break;
    default: break;
    }
}

/* Send MSG_STATUS to the phone/watch: play state, battery, speed, volume,
 * position, last score, timer minutes, title. Sent every 1 s from app_loop()
 * and on BT_EVT_HELLO. bt_remote_send() queues it as AT+GATTSEND, or returns
 * -1 at once when no phone/watch is connected over BLE (cheap to call).
 * play_state: 0 stopped, 1 playing, 2 paused, 3 recording, 4 practising. */
static void push_watch_status(void)
{
    struct link_status s;
    memset(&s, 0, sizeof s);
    if (rec_active()) s.play_state = 3;
    else if (practice_state() != PR_IDLE) s.play_state = 4;
    else s.play_state = engine_state() == ENG_PLAYING ? 1 : engine_state() == ENG_PAUSED ? 2 : 0;
    s.battery_pct = g_app.battery_pct;
    s.speed_x100 = g_set.speed_x100;
    s.volume_pct = g_set.volume;
    s.position_ms = engine_pos_ms();
    s.duration_ms = engine_duration_ms();
    s.last_score = g_app.last_score;
    /* minutes left, rounded up, saturated to 255 (uint8_t field) */
    s.vib_timer_min = (uint8_t)(vt_mode() != VT_OFF ? (vt_remaining_s() + 59u) / 60u > 255u ? 255u : (vt_remaining_s() + 59u) / 60u : 0u);
    const char *base = files_basename(engine_path());
    int i = files_index_of(engine_path());
    strncpy(s.title, i >= 0 ? files_get((uint32_t)i)->show : base, sizeof s.title - 1u);
    bt_remote_send(MSG_STATUS, &s, sizeof s);
}

/* ------------------------------------------------------ battery / power */
/* Li-ion voltage (mV, no load) -> charge %, by linear interpolation in a
 * rough discharge curve. Voltage sags under load (speaker, BT), so the
 * percentage is only approximate. Example: 3725 mV -> 30 + 25*15/50 = 37 %. */
static uint8_t battery_pct(uint32_t mv)
{
    static const uint16_t lut[][2] = { {4150,100}, {4000,85}, {3900,70}, {3800,55}, {3750,45},
                                       {3700,30}, {3650,18}, {3550,8}, {3400,0} };
    if (mv >= lut[0][0]) return 100;
    for (unsigned i = 1; i < sizeof lut / sizeof lut[0]; i++)
        if (mv >= lut[i][0])
            return (uint8_t)(lut[i][1] + (mv - lut[i][0]) * (lut[i - 1][1] - lut[i][1]) / (lut[i - 1][0] - lut[i][0]));
    return 0;
}

/* Every 1 s: measure the battery, warn once below 3.55 V, power off after
 * three consecutive readings below 3.40 V (3 s, filters load spikes).
 * The 1.5 s delay before power-off lets the user read the toast; it blocks
 * the loop, which is acceptable because the device is shutting down. */
static void poll_battery(void)
{
    static int warned, low_count;
    /* ADC sees VBAT through a resistor divider (board.h VBAT_DIVIDER) */
    uint32_t mv = (uint32_t)((float)adc_read_mv(ADC_CH_VBAT) * VBAT_DIVIDER);
#ifdef HAS_CHG_STAT
    g_app.charging = !gpio_read(PIN_CHG_STAT);
#endif
    if (mv < 1000u) { g_app.battery_mv = 0; g_app.battery_pct = 100; return; }   /* no battery: USB powered board */
    g_app.battery_mv = (uint16_t)mv;
    g_app.battery_pct = battery_pct(mv);
    if (g_app.charging) { warned = 0; low_count = 0; return; }
    if (mv < 3550u && !warned) { warned = 1; app_alert(ALERT_LOW_BATTERY, VIB_HEARTBEAT, g_app.battery_pct, "Battery low - please charge"); }
    if (mv < 3400u) { if (++low_count >= 3) { app_toast("Battery empty"); delay_ms(1500); app_power_off(); } }
    else low_count = 0;
}

/*
 * Make the PLAY button an EXTI wake-up source for STOP mode (falling edge =
 * press, since the button is active low). Register steps:
 *   SYSCFG->EXTICR[pin/4] : 4-bit field per line selects the port (0=A,1=B..)
 *   EXTI->FTSR            : falling-edge trigger
 *   EXTI->PR = bit        : clear a stale pending flag (write 1 to clear)
 *   EXTI->IMR             : unmask the interrupt line
 *   NVIC                  : enable the EXTI IRQ that serves this line
 * WFI only wakes on an enabled interrupt, hence the NVIC enable.
 * Only EXTI0/EXTI1 handlers exist below (PLAY is pin 1 on the Discovery,
 * pin 0 on the PCB); the #error under this function stops the build if PLAY
 * moves to another pin, because the startup file's default handler would
 * hang the core on wake-up. Add the matching EXTIx_IRQHandler then.
 */
static void setup_wake_button(void)
{
    /* PLAY button = EXTI line <pin>, port index from the GPIO base address */
    GPIO_TypeDef *port = k_btn_pins[IN_PLAY].port;
    uint32_t pin = k_btn_pins[IN_PLAY].pin;
    uint32_t idx = ((uint32_t)port - (uint32_t)GPIOA) / 0x400u;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    SYSCFG->EXTICR[pin / 4u] = (SYSCFG->EXTICR[pin / 4u] & ~(0xFu << (4u * (pin % 4u)))) | (idx << (4u * (pin % 4u)));
    EXTI->FTSR |= 1u << pin;
    EXTI->PR = 1u << pin;
    EXTI->IMR |= 1u << pin;
    NVIC_EnableIRQ(pin == 0u ? EXTI0_IRQn : pin == 1u ? EXTI1_IRQn : pin == 2u ? EXTI2_IRQn :
                   pin == 3u ? EXTI3_IRQn : pin == 4u ? EXTI4_IRQn : pin < 10u ? EXTI9_5_IRQn : EXTI15_10_IRQn);
}
/* Compile-time check of the PLAY pin number. PIN_BTN_PLAY expands to
 * "GPIOx, n"; AB_PIN_NUMBER((PIN_BTN_PLAY)) expands the macro first, then
 * keeps the second argument n. */
#define AB_PIN_NUMBER_(port, pin) pin
#define AB_PIN_NUMBER(args)       AB_PIN_NUMBER_ args
#if AB_PIN_NUMBER((PIN_BTN_PLAY)) > 1
#error "PLAY button is not on pin 0 or 1: add an EXTIx_IRQHandler for its EXTI line in app.c"
#endif

/* Wake-up only: clear the pending bit so the IRQ does not re-enter forever.
 * The actual work continues in app_power_off() after enter_stop() returns. */
void EXTI0_IRQHandler(void) { EXTI->PR = 1u << 0; }
void EXTI1_IRQHandler(void) { EXTI->PR = 1u << 1; }

/* Enter STOP mode (RM0090 5.3.5): all clocks in the 1.2 V domain stop,
 * SRAM and registers are kept, so execution continues after __WFI() when
 * an EXTI line (PLAY button or the RTC wake-up timer, EXTI 22) fires.
 * SysTick does not run in STOP, so millis() does not advance while asleep. */
static void enter_stop(void)
{
    PWR->CR |= PWR_CR_LPDS;                     /* regulator in low-power mode */
    PWR->CR &= ~PWR_CR_PDDS;                    /* STOP, not STANDBY */
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;          /* WFI -> deep sleep (STOP) instead of SLEEP */
    __DSB();                                    /* finish all memory writes before sleeping */
    __WFI();
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
    clock_init();                               /* STOP leaves us on HSI 16 MHz */
}

/*
 * "Off" = STOP mode loop. Never returns: power-on is a full reset.
 * Sequence: stop practice/recording, save settings and position, fade out
 * with a long vibration (vibra_update driven by hand, 700 ms), power down
 * display, codec, I2S, Bluetooth module, LED and motor, wait for PLAY to be
 * released (else the press that turned us off would wake us at once),
 * arm the PLAY wake-up, then sleep.
 * In the loop: an RTC wake-up (at most every hour, sooner if a vibration
 * timer is due) runs vt_update() and vibrates if a timer fired; a PLAY wake
 * needs the button held for 1 s, then NVIC_SystemReset() boots normally.
 * Called from the PLAY long hold, the menu (ui.c), auto-off and low battery.
 */
void app_power_off(void)
{
    LOGI("app", "power off");
    usb_port_shutdown();                        /* the drive vanishes from the computer; keyboard 5 V off */
    practice_stop();
    rec_stop();
    save_position();
    settings_save();
    engine_pause();
    vibra_play(VIB_LONG);
    for (uint32_t t0 = millis(); millis() - t0 < 700u;) vibra_update(millis());
    oled_power(0);
    wm8960_power_down();
    i2s_audio_stop();
    gpio_write(PIN_BT_RESET, 0);                /* Bluetooth module held in reset (lowest current) */
    led_set(0, 0, 0);
    vib_pwm_set(0);
    while (!gpio_read(k_btn_pins[IN_PLAY].port, k_btn_pins[IN_PLAY].pin)) { }   /* wait for release */
    delay_ms(50);
    setup_wake_button();

    for (;;) {
        /* 0 = no RTC wake-up (timer off): only PLAY can wake the device */
        rtc_set_wakeup(vt_seconds_until_next() ? (vt_seconds_until_next() > 3600u ? 3600u : vt_seconds_until_next()) : 0u);
        enter_stop();
        if (!gpio_read(k_btn_pins[IN_PLAY].port, k_btn_pins[IN_PLAY].pin)) {
            uint32_t t0 = millis();                 /* must hold PLAY for 1 s to power on */
            while (!gpio_read(k_btn_pins[IN_PLAY].port, k_btn_pins[IN_PLAY].pin) && millis() - t0 < 1000u) { }
            if (millis() - t0 >= 1000u) NVIC_SystemReset();   /* clean start, resumes the last file */
            continue;
        }
        vt_event_t ev = vt_update();                /* woken by the RTC: timer due? */
        if (ev.fired) {
            vibra_play((vib_pattern_t)ev.pattern);
            while (vibra_busy()) vibra_update(millis());
        }
    }
}

/* ------------------------------------------------------------ SD card swap */
/*
 * Stop everything that has a file open on the card, then unmount it.
 * save = 1 (card still in the slot, e.g. before USB mode): first store the
 * play position and settings, while they can still be written.
 */
static void release_card(int save)
{
    if (practice_state() != PR_IDLE) practice_stop();
    if (rec_active()) { if (g_app.screen == SCR_RECORD) voice_memo_toggle(); else rec_stop(); }
    if (save) {
        save_position();
        settings_save();
    }
    s_gap = 0;
    sub_close(&s_sub);
    ui_card_released();                                 /* e.g. the review list reader */
    engine_close();                                     /* playback reads from the card */
    g_app.ab_stage = 0;
    files_unmount();
    g_app.sd_ok = 0;
}

/* Show the folder of the last file and reopen it paused at its position
 * (boot, and after USB mode). Falls back to the root folder. */
static void open_start_folder(void)
{
    files_open_dir("/");
    if (g_set.resume && g_set.last_file[0]) {
        /* show the folder of the last file, so NEXT/PREV continue there */
        char dir[128];
        strncpy(dir, g_set.last_file, sizeof dir - 1u);
        dir[sizeof dir - 1u] = 0;
        char *slash = strrchr(dir, '/');
        if (slash) { *slash = 0; files_open_dir(dir[0] ? dir : "/"); }
        app_open_file(g_set.last_file, g_set.last_pos_ms, 0);
    }
}
/*
 * Called every 1 s. files.c mounts the card once; this keeps that state in
 * step with the card-detect switch (sd_present(), drv/sdcard.c).
 *   removed : stop practice / recording / playback (their files are gone),
 *             close subtitles, unmount, sd_ok = 0. Nothing is written.
 *   inserted: mount again, up to 3 tries one second apart (the contacts
 *             settle while the card slides in). Only on insertion, so an
 *             unreadable card is not re-initialised every second.
 * A read error with the card still present is left to FatFs, which
 * re-initialises the card on its next access.
 */
static void poll_sd_card(void)
{
    static int s_was_present = -1, s_mount_tries;
    if (s_usb_mode) return;                             /* the computer owns the card */
    int present = sd_present();
    if (s_was_present < 0) s_was_present = present;     /* first call: boot state */
    if (present && !s_was_present) s_mount_tries = 3;   /* insertion edge */
    s_was_present = present;

    if (!present && g_app.sd_ok) {
        LOGI("app", "SD card removed");
        release_card(0);                                /* nothing can be written any more */
        if (g_app.screen == SCR_FILES) g_app.screen = SCR_PLAYER;
        app_toast("Card removed");
    } else if (present && !g_app.sd_ok && s_mount_tries) {
        s_mount_tries--;
        if (files_mount() == 0) {
            g_app.sd_ok = 1;
            s_mount_tries = 0;
            files_open_dir("/");
            app_toast("Card inserted");
        } else if (!s_mount_tries) {
            app_toast("Card not readable");
        }
    }
}

/* ------------------------------------------------------------ USB drive */
/*
 * A computer on the USB-C cable opens the microSD card as a USB drive
 * (drv/usb_otg.c, drv/usb_msc.c). Only one side may use the card at a time:
 *
 *   computer configures us (it will mount the drive)
 *       -> stop practice / recording / playback, save position + settings,
 *          unmount FatFs, msc_set_medium(1): the card is the computer's.
 *          Screen "USB drive"; playback commands answer "eject first".
 *   computer ejects the drive (START STOP UNIT), cable out, MENU held
 *   for the long-press time, or no configuration for 3 s
 *       -> msc_set_medium(0), mount the card again, reopen the last file
 *          (it may have been deleted: then just the folder list).
 * After an eject or a MENU hold the USB link stays off until the cable is
 * unplugged (s_usb_hold), so the device does not grab the card back.
 * A charger without data lines never configures us: playback goes on.
 */
int app_usb_mode(void) { return s_usb_mode; }

static void usb_enter(uint32_t now)
{
    LOGI("app", "USB drive: card handed to the computer");
    if (g_app.sd_ok) release_card(1);
    msc_set_medium(1);
    s_usb_mode = 1;
    s_usb_seen_ms = now;
    g_app.screen = SCR_USB;
    vibra_play(VIB_SHORT);
}

static void usb_leave(const char *why)
{
    LOGI("app", "USB drive: %s, card back", why);
    msc_set_medium(0);
    s_usb_mode = 0;
    g_app.screen = SCR_PLAYER;
    g_app.sd_ok = files_mount() == 0;
    if (g_app.sd_ok) open_start_folder();
    app_toast(g_app.sd_ok ? "%s" : "Card not readable", why);
}

/* On the USB screen only a long MENU press does something: leave USB mode
 * without unplugging (the computer should have ejected the drive first). */
static void usb_screen_button(int in, click_event_t e)
{
    if (in == IN_MENU && e == CLICK_LONG) {
        s_usb_hold = 1;
        usb_leave("USB stopped");
    } else if (e == CLICK_SINGLE) {
        app_toast("Eject on PC, unplug");
    }
}

/* Every main-loop pass (usb_poll is cheap when nothing is connected). */
static void usb_process(uint32_t now)
{
    /* USB drive allowed unless held after an eject; keyboard / mouse per
     * setting. usb_port.c picks the role from the cable (drv/usb_port.h). */
    usb_port_poll(now, g_set.usb_drive && !s_usb_hold, g_set.usb_keys);
    if (!usb_vbus()) s_usb_hold = 0;                    /* unplugged: the next cable works again */

    if (!s_usb_mode) {
        if (usb_configured() && !s_usb_hold) usb_enter(now);
        return;
    }
    if (usb_configured()) s_usb_seen_ms = now;
    if (msc_ejected())              { s_usb_hold = 1; usb_leave("Ejected"); }
    else if (!usb_vbus())           usb_leave("USB unplugged");
    else if (!g_set.usb_drive)      usb_leave("USB drive off");
    else if (now - s_usb_seen_ms > 3000u) usb_leave("USB stopped");   /* computer gave up on us */
}

/* ------------------------------------------------------------- init/loop */
/*
 * One-time start-up, called from main() after board_init(). Order matters:
 *   - settings_defaults() first, so every module sees valid g_set values
 *     even without an SD card; settings_load() overrides them if mounted.
 *   - the OLED splash early, so the user sees something during the slower
 *     codec / SD / Bluetooth init.
 *   - click detectors after settings_load() (they copy the user's
 *     double-click / long-press times).
 *   - resume the last file (paused) only after the folder is listed.
 * LED: blue while starting, green when ready.
 * Missing hardware (codec, OLED, SD) is logged and tolerated, not fatal.
 */
void app_init(void)
{
    memset(&g_app, 0, sizeof g_app);
    g_app.last_score = 255;
    settings_defaults();

    for (int i = 0; i <= IN_ENC; i++) gpio_in(k_btn_pins[i].port, k_btn_pins[i].pin, GPIO_PULLUP);
    gpio_in(PIN_JACK_DETECT, GPIO_PULLUP);
#ifdef HAS_CHG_STAT
    gpio_in(PIN_CHG_STAT, GPIO_PULLUP);
#endif
    led_init();
    led_set(0, 0, 1);
    adc_init();
    encoder_init();
    vibra_init();
    int lsi = rtc_init();
    i2c_init();
    g_app.oled_ok = oled_init() == 0;
    ui_splash();
    g_app.codec_ok = wm8960_init() == 0;
    if (!g_app.codec_ok) LOGE("app", "codec missing: wired audio off, Bluetooth still works");

    g_app.sd_ok = files_mount() == 0;
    if (g_app.sd_ok) settings_load();
    vibra_set_strength(g_set.vib_strength);
    vibra_enable(g_set.vib_enabled);
    if (lsi == 1) LOGI("app", "RTC on LSI (no 32 kHz crystal): timers may drift");

    /* max_clicks: 2 for buttons with no triple-click action (a double click
     * then fires without waiting), 3 for PLAY, PRACTICE and the headsets */
    for (int i = 0; i < IN_COUNT; i++) {
        click_init(&s_click[i], i == IN_PREV || i == IN_NEXT || i == IN_MENU || i == IN_BT || i == IN_ENC ? 2 : 3);
    }
    hid_clicks_init();                          /* USB keyboard / mouse: same click rules as the buttons */
    apply_click_timing();                       /* double-click / long-press times from g_set */
    s_click[IN_BTKEY].debounce_ms = 0;          /* events are already clean, no bounce */
    s_click[IN_HEADSET].debounce_ms = 40;       /* polled every 10 ms; the ADC level is noisier */

    engine_init();
    engine_set_volume(g_set.volume);
    engine_set_speed((float)g_set.speed_x100 / 100.0f);

    bt_init(g_set.bt_name);                     /* resets + configures the module; auto-connect on BT_EVT_READY */

    /* restart the vibration timer that was running before power-off
     * (its countdown starts again from the full duration) */
    if (g_set.vib_mode != VT_OFF) vt_start((vt_mode_t)g_set.vib_mode, g_set.vib_minutes);

    if (g_app.sd_ok) open_start_folder();
    usb_port_init();                            /* USB drive (computer) or keyboard / mouse (OTG adapter) */
    console_init();
    g_app.screen = SCR_PLAYER;
    g_app.last_input_ms = millis();
    led_set(0, 1, 0);
    LOGI("app", "ready. SD %s, codec %s, display %s", g_app.sd_ok ? "ok" : "MISSING",
         g_app.codec_ok ? "ok" : "MISSING", g_app.oled_ok ? "ok" : "MISSING");
}

/*
 * One pass of the super-loop; main() calls it forever. Each step does a
 * small slice of work and returns. Periodic jobs use every_ms() timestamps:
 *     2 ms  buttons, knob, BT key          10 ms  wired headset button
 *   100 ms  UI render into the frame buffer 500 ms  vibration timer, jack, autosave
 *     1 s   battery, watch status, LED, auto-off   5 s  module health
 * engine_process() runs twice per pass so the output FIFO is refilled even
 * if a step in between was slow.
 * HINT: to find a step that blocks too long, wrap it with DWT->CYCCNT reads
 *       (168 cycles = 1 us) and log the maximum; the console 'status'
 *       command shows the underrun count.
 */
void app_loop(void)
{
    static uint32_t t_in, t_ui, t_slow, t_status, t_ping, t_vt;
    uint32_t now = millis();                            /* note: sampled once, before the work below */

    engine_process();                                   /* audio first: keep the FIFO full */
    usb_process(now);                                   /* USB drive: connect, SCSI commands */
    bt_poll(on_bt_event);
    if (every_ms(&t_in, 2)) poll_inputs();
    if (g_app.jack && every_ms(&t_slow, 10)) poll_headset_button(now);
    practice_process();
    if (g_app.screen == SCR_RECORD) rec_process();
    engine_process();
    sub_process(&s_sub);                                /* index ~256 bytes of subtitles */
    if (s_sub.overflow && !s_sub_warned) { s_sub_warned = 1; app_toast("Subtitles: first %u lines", (unsigned)SUB_MAX_CUES); }
    gap_process(now);
    ui_process();                                       /* e.g. Review list loading */
    vibra_update(now);

    /* Bluetooth music: playback (re)started -> make sure the module streams.
     * A headset pause stops the A2DP stream; our own pause does not. */
    static eng_state_t s_prev_state;
    eng_state_t es = engine_state();
    if (es == ENG_PLAYING && s_prev_state != ENG_PLAYING && engine_route() == ROUTE_BT) bt_resume_stream();
    /* Playback just stopped for ANY reason (button, headset, unplug, gap
     * pause, end of file, ...): store the position now. settings_autosave()
     * below then writes config.ini ~5 s later, while nothing plays. */
    if (es != ENG_PLAYING && s_prev_state == ENG_PLAYING) save_position();
    s_prev_state = es;

    /* playlist: what to do at the end of a file */
    /* (REPEAT_ALL and REPEAT_SHUFFLE both go to open_neighbour) */
    if (engine_state() == ENG_ENDED && practice_state() == PR_IDLE) {
        if (g_set.repeat_mode == REPEAT_ONE) { engine_seek_ms(0); engine_play(); }
        else if (g_set.repeat_mode != REPEAT_OFF) open_neighbour(+1);
        else { engine_stop(); app_alert(ALERT_TRACK_END, VIB_SHORT, 0, "End of file"); }
    }

    if (every_ms(&t_vt, 500)) {
        vt_event_t ev = vt_update();
        if (ev.fired) app_alert(ALERT_TIMER, ev.pattern, vt_mode() == VT_OFF ? 0u : (uint16_t)(vt_remaining_s() / 60u), ev.text);

        /* headphone jack: switch codec output headphones <-> speaker and
         * pause on unplug (like a phone, never blast the speaker) */
        int jack = !gpio_read(PIN_JACK_DETECT);             /* low = plug inserted */
        if (jack != g_app.jack) {
            g_app.jack = (uint8_t)jack;
            s_hs_no_mic = 0;
            wm8960_select_output(jack);
            if (!jack && engine_route() == ROUTE_WIRED && engine_state() == ENG_PLAYING) engine_pause();   /* unplugged */
            app_toast(jack ? "Headphones" : "Speaker");
        }
        /* Never write config.ini while audio plays or the recorder writes:
         * the SD write blocks the loop long enough to risk an underrun.
         * Pending changes are written ~5 s after playback stops (see
         * settings.c) and always at power-off. Without a card there is
         * nothing to write to (and each try would re-init the SD driver). */
        if (engine_state() != ENG_PLAYING && !rec_active() && g_app.sd_ok)
            settings_autosave();                            /* writes config.ini if dirty long enough */
    }
    if (every_ms(&t_status, 1000)) {
        poll_sd_card();
        poll_battery();
        push_watch_status();
        if (engine_state() == ENG_PLAYING) save_position();
        /* LED (r, g, b): red = battery < 10 %, green = playing/recording,
         * blue = headset connected */
        led_set(g_app.battery_pct < 10, engine_state() == ENG_PLAYING || rec_active(), g_app.bt_conn >= BT_CONNECTED);
        /* Auto-off: idle (not playing, recording or practising) for
         * auto_off_min minutes since the last input. The difference is signed:
         * `now` was read at the top of this pass and an input handled later in
         * the same pass sets last_input_ms a little AFTER now. Unsigned, that
         * would wrap to ~4e9 ms and switch the device off right after a press. */
        if (g_set.auto_off_min && engine_state() != ENG_PLAYING && !rec_active() && practice_state() == PR_IDLE && !s_usb_mode &&
            (int32_t)(now - g_app.last_input_ms) > (int32_t)((uint32_t)g_set.auto_off_min * 60000u)) {
            app_toast("Auto power off");
            app_power_off();
        }
    }
    if (every_ms(&t_ping, 5000)) {
        g_app.bt_ok = (uint8_t)(bt_ready() && bt_ms_since_rx() < 15000u);   /* the driver polls the module */
    }
    if (every_ms(&t_ui, 100)) ui_render();              /* draw into RAM, ~10 fps */
    oled_flush_step();                                  /* send one display page per pass */
    console_poll();
}
