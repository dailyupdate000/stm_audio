/* practice.c -- shadowing practice state machine. See practice.h for the
 * flow and docs/user_manual.md section 3 for what the user sees.
 * practice.c —— 影子跟读（shadowing）练习状态机。流程见 practice.h，
 * 用户看到的内容见 docs/user_manual.md 第 3 节。 */
/*
 * This file is the glue around the practice algorithms; it does no signal
 * processing itself. One attempt goes:
 * 本文件是练习算法外围的粘合层，自身不做任何信号处理。一次尝试的流程如下：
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
 *   PREPARE   暂停，选择短语，等待蓝牙语音链路（SCO）建立
 *   LISTEN    播放短语；音频引擎把它的 16 kHz 单声道混音“分接”（tap）到
 *             feat_push(&s_ref_fs)  -> 参考特征帧 s_ref[]
 *   YOURTURN  提示音 + 振动，暂停 350 ms
 *   RECORD    recorder.c 录制麦克风，直到出现 end_silence_ms 的静音；
 *             它把数据送入 feat_push(&s_user_fs) -> 用户帧 s_user[]，
 *             同时写一个 WAV 文件（用于“听自己的录音”）
 *   ANALYZE   compare_run()（practice/compare.c：VAD、DTW、评分、旋律）
 *   RESULT    显示结果，记录到 stats.csv，发送到手机
 *
 * Audio is never stored for the comparison: only the 22-byte feature frames.
 * 比较时从不保存音频：只保存 22 字节的特征帧。
 *
 * Memory: s_ref (600 frames x 22 B = 13.2 KB) and s_user (850 x 22 B =
 * 18.7 KB) live in CCM. The DTW back-pointer workspace (16 KB) is borrowed
 * from the audio engine's time-stretch buffer during ANALYZE
 * (engine_scratch()), which is why the engine must be paused there.
 * 内存：s_ref（600 帧 x 22 B = 13.2 KB）和 s_user（850 x 22 B = 18.7 KB）
 * 位于 CCM 中。DTW 回溯指针工作区（16 KB）在 ANALYZE 期间借用音频引擎的
 * 变速不变调（time-stretch）缓冲区（engine_scratch()），因此此时引擎必须暂停。
 *
 * Everything runs from the main loop via practice_process(); the UI calls
 * the other practice_*() functions on button presses.
 * 一切都在主循环中通过 practice_process() 运行；UI 在按键按下时调用其他
 * practice_*() 函数。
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

#define MAX_PHRASE_MS 12000u            /* = FEAT_MAX_REF frames / = FEAT_MAX_REF 帧 */
/* Bluetooth: how long PREPARE waits for the headset's SCO (voice) link
 * before playing anyway.
 * 蓝牙：PREPARE 等待耳机 SCO（语音）链路的最长时间，超时后照常播放。 */
#define SCO_WAIT_MS   4000u

/* State. Times are ms in the lesson file. s_end_known = 0 means s_end is
 * only a guess (start + 12 s) until the pause detector or the end of
 * playback fixes it during LISTEN. s_t0 = millis() when the state began.
 * 状态。时间均为课程文件中的毫秒数。s_end_known = 0 表示 s_end 只是一个
 * 猜测值（start + 12 s），直到 LISTEN 期间停顿检测器或播放结束将其确定。
 * s_t0 = 进入该状态时的 millis()。 */
static pr_state_t s_st;
static uint32_t   s_start, s_end, s_t0;
static int        s_end_known;
static char       s_file[128];
static char       s_attempt[64];
static AB_CCM feat_frame_t s_ref[FEAT_MAX_REF];
static AB_CCM feat_frame_t s_user[FEAT_MAX_USER];
/* words of the subtitle line and which were wrong (map_words()); CCM: the
 * CPU only reads them, no DMA
 * 字幕行中的单词以及哪些读错了（map_words()）；放在 CCM：只有 CPU 读取，
 * 不涉及 DMA */
static AB_CCM sub_words_t s_words;
static AB_CCM uint8_t     s_word_bad[SUB_MAX_WORDS];
static feat_stream_t s_ref_fs, s_user_fs;
static cmp_result_t  s_res;
static int           s_sel, s_err_cursor;
static phrase_src_t  s_src;
static pr_view_t     s_view;
static uint32_t      s_ab_a, s_ab_b;           /* A-B loop to restore after practice / 练习结束后要恢复的 A-B 循环 */
static int           s_ab_saved;

/* Screen title per state; indexed by pr_state_t, so keep the order in sync.
 * 每个状态的屏幕标题；以 pr_state_t 为索引，因此顺序必须保持一致。 */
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
    if (g->kind != CMP_MISMATCH && g->kind != CMP_MISSING) return 0;   /* EXTRA: no word / EXTRA：没有对应单词 */
    return sub_words_in_range(&s_words, s_start + g->ref_start_ms, s_start + g->ref_end_ms, first, last) > 0;
}

/*
 * Mark the words of the subtitle line that the wrong segments cover.
 * The line must lie inside the phrase (give or take 300 ms), so a phrase
 * that is only part of a line (A-B) or spans several lines falls back to
 * the timeline. Words without time tags are spread over the part of the
 * phrase where the original really speaks (ref_speech_start/ms from the
 * comparison's VAD), which is tighter than the subtitle times.
 * 标记字幕行中被错误片段覆盖的单词。
 * 字幕行必须位于短语之内（允许 ±300 ms），因此只占一行一部分（A-B）或
 * 跨越多行的短语会退回到时间轴显示。没有时间标签的单词会被均匀分布到
 * 短语中原声真正说话的部分（来自比较阶段 VAD 的 ref_speech_start/ms），
 * 这比字幕时间更精确。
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

/* "station, bank" -> buf: the wrong words, for the log and the alert
 * "station, bank" -> buf：读错的单词，用于日志和提醒 */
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
 * melody was measured (too little voiced speech, or the check is off).
 * 结果界面：在单词视图和旋律视图之间切换。如果没有测得旋律（浊音语音太少，
 * 或该检查已关闭），则拒绝切换并弹出提示（toast）。 */
void practice_toggle_view(void)
{
    if (s_st != PR_RESULT) return;
    if (!s_res.pitch_valid) { app_toast(g_set.pitch_feedback ? "Melody: too little voice" : "Melody check is off"); return; }
    s_view = s_view == PRV_WORDS ? PRV_MELODY : PRV_WORDS;
}

/* A subtitle line as a practice phrase: a little air before and after, so
 * the first consonant and the fading last vowel are not cut off.
 * 把一行字幕作为练习短语：前后各留一点余量，以免截掉开头的辅音和
 * 逐渐减弱的末尾元音。 */
#define SUB_LEAD_MS  120u
#define SUB_TAIL_MS  200u
/* Set s_start/s_end from a subtitle cue (ms), capped to 12 s and to the
 * file length. Always returns 1.
 * 根据字幕条目（cue，单位 ms）设置 s_start/s_end，长度上限为 12 s 且不超过
 * 文件长度。总是返回 1。 */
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
 * mic_gain_db first (recorder.c logs the speech ms it heard at "stop").
 * 选择麦克风：通过蓝牙时耳机麦克风经 HFP 传入，无需处理；否则使用编解码器的
 * 耳机麦克风或板载麦克风（AUTO = 插入耳机插头时用耳机麦克风），并设置配置的增益。
 * 提示：如果每次尝试都得到 "No voice heard"（未听到声音），请先检查这里的选择和
 * mic_gain_db（recorder.c 会在 "stop" 时记录它听到的语音毫秒数）。 */
static void select_mic(void)
{
    if (engine_route() == ROUTE_BT) return;                  /* mic comes from the headset over HFP / 麦克风经 HFP 来自耳机 */
    int headset = g_set.mic_source == MIC_HEADSET || (g_set.mic_source == MIC_AUTO && g_app.jack);
    wm8960_select_mic(headset ? WM_MIC_HEADSET : WM_MIC_ONBOARD);
    wm8960_set_mic_gain(g_set.mic_gain_db);
}

/* For a detected (PHRASE_AUTO) phrase starting at s_start: end it 50 ms
 * before the next phrase start that the pause detector has already seen,
 * looking at least 500 ms ahead (so the phrase is >= 0.5 s) and at most 12 s.
 * If none is known yet (that part of the file was never played), use
 * start + 12 s as a provisional end; LISTEN refines it on the next PH_END.
 * 对于从 s_start 开始的自动检测（PHRASE_AUTO）短语：在停顿检测器已经见过的
 * 下一个短语起点之前 50 ms 处结束，向前至少看 500 ms（使短语 >= 0.5 s），
 * 最多看 12 s。如果还不知道下一个起点（文件这部分从未播放过），则用
 * start + 12 s 作为临时终点；LISTEN 会在下一个 PH_END 时修正它。 */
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
 * detach the feature tap, clear the old result, go to PREPARE.
 * （重新）开始对当前短语的一次尝试：停止录音和播放，断开特征分接，
 * 清除旧结果，进入 PREPARE。 */
static void go_prepare(void)
{
    uint32_t dummy;
    rec_stop();
    engine_pause();
    engine_set_ref_tap(0);
    (void)engine_phrase_event(&dummy);                       /* drop stale events / 丢弃过期事件 */
    memset(&s_res, 0, sizeof s_res);
    s_words.n = 0;                                          /* no word marks from the last phrase / 不保留上一短语的单词标记 */
    s_sel = -1;
    s_err_cursor = 0;
    s_st = PR_PREPARE;
    s_t0 = millis();
}

/* Common part of every practice start: route, mic, folders, screen.
 * 每次开始练习的公共部分：音频路由、麦克风、文件夹、屏幕。 */
/* Voice mode switches the engine to 16 kHz (FEAT_FS), which is what the
 * feature tap needs: the engine only calls feat_push() at that rate.
 * 语音模式把引擎切换到 16 kHz（FEAT_FS），这正是特征分接所需要的：
 * 引擎只在该采样率下调用 feat_push()。 */
static void enter_practice(void)
{
    strncpy(s_file, engine_path(), sizeof s_file - 1u);
    /* An A-B loop would fight with engine_stop_at() (it jumps back to A at B),
     * so it is switched off while practising and restored afterwards.
     * A-B 循环会与 engine_stop_at() 冲突（它在 B 处跳回 A），
     * 因此练习期间关闭它，练习结束后再恢复。 */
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
 * detected phrase.
 * PRACTICE 按键：在当前位置选择短语，按边界的精确程度依次尝试（见 practice.h）：
 * A-B 区间、字幕行、自动检测的短语。 */
void practice_start(void)
{
    if (!engine_path()[0]) { app_toast("Open a file first"); return; }
    uint32_t pos = engine_pos_ms(), a, b;
    sub_t *subs = app_subtitles();

    if (engine_loop(&a, &b) && b > a) {                      /* 1. the user's A-B range / 1. 用户的 A-B 区间 */
        if (b - a > MAX_PHRASE_MS) { app_toast("A-B too long (max 12 s)"); return; }
        s_start = a; s_end = b; s_end_known = 1; s_src = PHRASE_AB;
    } else if (subs && sub_cue_at(subs, pos, &a, &b)) {       /* 2. the subtitle line here / 2. 此处的字幕行 */
        phrase_from_subtitle(a, b);
    } else if (subs && sub_prev_cue(subs, pos + 1u, &a, &b) && pos >= b && pos - b < 3000u) {
        /* The last line ended less than 3 s ago (measured from its END b, so
         * long lines work too; docs/practice_features.md).
         * 上一行字幕在不到 3 s 前结束（从其结束点 b 开始计算，因此长字幕行
         * 也适用；见 docs/practice_features.md）。 */
        phrase_from_subtitle(a, b);                          /*    (just after a line ended) / （刚好在一行结束之后） */
    } else {                                                 /* 3. detected phrase / 3. 自动检测的短语 */
        /* Last phrase start at or before the position; if the detector has
         * none (file just opened, or seeked), start 300 ms back.
         * 取当前位置或之前最近的短语起点；如果检测器还没有（文件刚打开或
         * 刚跳转过），则从 300 ms 之前开始。 */
        if (!engine_phrase_start_before(pos, &s_start)) s_start = pos > 300u ? pos - 300u : 0u;
        find_end();
        s_src = PHRASE_AUTO;
    }
    enter_practice();
}

/* Practise an exact range [a, b) in ms (Review list, console `range`),
 * cut to 12 s.
 * 练习一个精确区间 [a, b)（单位 ms；来自复习列表或控制台 `range` 命令），
 * 截断到 12 s。 */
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
 * the player at the end of the phrase so normal playback continues there.
 * 退出练习：撤销 enter_practice() 所做的全部更改（语音模式、HFP、A-B 循环），
 * 如果正在播放用户的 WAV 则重新打开课程文件，并把播放器停在短语末尾，
 * 使普通播放从那里继续。 */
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
    if (s_ab_saved) engine_set_loop(s_ab_a, s_ab_b);         /* give the A-B loop back / 恢复 A-B 循环 */
    s_ab_saved = 0;
    s_st = PR_IDLE;
    g_app.screen = SCR_PLAYER;
}

/* Append one line per scored attempt to AB_STATS (stats.csv); the header is
 * written when the file is new. This log is the only input of the Review
 * list (practice/review.c), so keep the column order: review.c parses the
 * numbers from the right-hand end.
 * PITFALL: dates come from the RTC; with the clock not set, review "due
 * today" is meaningless.
 * 每次评分的尝试向 AB_STATS（stats.csv）追加一行；新文件时先写表头。
 * 该日志是复习列表（practice/review.c）的唯一输入，因此要保持列顺序：
 * review.c 从行的右端开始解析数字。
 * 陷阱：日期来自 RTC；如果时钟没有设置，复习的“今天到期”就没有意义。 */
static void save_stats(void)
{
    FIL f;
    rtc_time_t t;
    rtc_get(&t);
    if (f_open(&f, AB_STATS, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;
    if (f_size(&f) == 0)
        f_printf(&f, "date,time,file,phrase_start_ms,phrase_len_ms,score,wrong_parts,speed_ratio_x100,playback_speed_x100,pitch_score\n");
    /* pitch_score: 0..100, or 255 when the melody was not measured. The Review
     * list (practice/review.c) reads this file back.
     * pitch_score：0..100，未测得旋律时为 255。复习列表（practice/review.c）
     * 会读回这个文件。 */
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
 * module sends as several notifications; the app joins them up to ';'.
 * 通过 BLE 把完整结果发送给手机/手表 App：经蓝牙模块的透明 GATT 服务发送
 * 一条 'R' 消息（见 docs/ble_gatt.md、tools/ble_remote）。最后一条结果会被保留：
 * 稍后连接的 App 用 'H'（HELLO）请求它。158 字节 -> 321 个字符的消息，
 * 模块会把它拆成多个通知（notification）发送；App 把它们拼接到 ';' 为止。 */
static struct link_result s_last_r;
static uint8_t s_have_last_r;

void practice_send_last_result(void)
{
    if (s_have_last_r) bt_remote_send(MSG_RESULT, &s_last_r, sizeof s_last_r);
}

/* Pack s_res into the compact struct link_result (shared/remote_protocol.h)
 * and send it. Conversions: user speed = 100 / speed_ratio (1.4x longer
 * than the original -> "71" = 0.71x), times to 16-bit ms, timeline to 4-bit
 * cells, melody 64 -> 32 bins.
 * 把 s_res 打包成紧凑的 struct link_result（shared/remote_protocol.h）并发送。
 * 转换：用户语速 = 100 / speed_ratio（比原声长 1.4 倍 -> "71" = 0.71x），
 * 时间转为 16 位毫秒，时间轴转为 4 位单元，旋律 64 -> 32 个分箱（bin）。 */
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
    for (unsigned b = 0; b < LINK_RESULT_BINS; b++)          /* two 4-bit bins per byte / 每字节两个 4 位分箱 */
        r.timeline[b / 2u] |= (uint8_t)((s_res.timeline[b] & 0x0Fu) << ((b & 1u) * 4u));
    for (unsigned k = 0; k < r.n_seg; k++) {
        r.seg[k].ref_start_ms = (uint16_t)s_res.seg[k].ref_start_ms;
        r.seg[k].ref_end_ms = (uint16_t)s_res.seg[k].ref_end_ms;
        r.seg[k].kind = s_res.seg[k].kind;
        r.seg[k].severity = s_res.seg[k].severity;
    }
    /* 64 melody bins -> 32: take whichever of each pair has a value
     * 64 个旋律分箱 -> 32 个：每对中取有值的那一个 */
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
 * ANALYZE：对收集到的帧运行比较并报告结果。
 * 严格程度：设置项 sensitivity_x100（50..200）-> cfg.sensitivity 0.5..2.0，
 * 用它去除 compare.c 中的阈值（越高越严格）。
 * 副作用：借用引擎的缓冲区作为 DTW 工作区（引擎处于暂停；之后由 engine_play()
 * 重建），更新本次会话统计，追加到 stats.csv，通过 BLE 发送结果，进入 PR_RESULT。
 */
static void analyse(void)
{
    cmp_config_t cfg = cmp_default_config;
    cfg.sensitivity = (float)g_set.sensitivity_x100 / 100.0f;
    uint32_t t = millis(), ws_bytes;
    void *ws = engine_scratch(&ws_bytes);                   /* engine is paused here / 此时引擎已暂停 */
    dtw_set_workspace(ws, ws_bytes);
    compare_run(s_ref, s_ref_fs.count, s_user, s_user_fs.count, &cfg, &s_res);
    if (!g_set.pitch_feedback) s_res.pitch_valid = 0;        /* melody check switched off / 旋律检查已关闭 */
    map_words();                                            /* which words were wrong / 哪些单词读错了 */
    /* HINT: this log line is the first thing to look at for a bad score:
     * very few ref or user frames point at the tap/recorder (e.g. the
     * engine not at 16 kHz), a long analysis time at the DTW band size.
     * 提示：分数异常时首先看这一行日志：参考帧或用户帧很少说明分接/录音有问题
     * （例如引擎不在 16 kHz），分析时间过长则与 DTW 带宽（band size）有关。 */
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
         * and wrong_parts columns, so keep the two in step.
         * 用于振动反馈和自动下一句的“通过”判定：分数足够高并且没有错误片段。
         * review.c 对日志中的 score 和 wrong_parts 列使用相同规则，两处要保持一致。 */
        int pass = s_res.score >= g_set.pass_score && s_res.n_seg == 0;
        /* Message priority: wrong parts, then a wrong sentence ending (only
         * if the melody was measured), then praise.
         * 消息优先级：先报错误部分，其次是句末语调错误（仅在测得旋律时），
         * 最后是表扬。 */
        char bad[48];
        bad_words_text(bad, sizeof bad);
        if (bad[0]) LOGI("practice", "wrong words (%s): %s", s_words.n_exact ? "exact" : "estimated", bad);
        /* with subtitle words the alert (also sent to the watch) names them
         * 有字幕单词时，提醒（也会发送到手表）会列出这些单词 */
        if (s_res.n_seg && bad[0]) snprintf(msg, sizeof msg, "Score %u - check: %s", s_res.score, bad);
        else if (s_res.n_seg) snprintf(msg, sizeof msg, "Score %u - %u part%s to fix", s_res.score, s_res.n_seg, s_res.n_seg > 1 ? "s" : "");
        else if (s_res.pitch_valid && s_res.end_ref && s_res.end_user != s_res.end_ref)
                         snprintf(msg, sizeof msg, "Score %u - ending should %s", s_res.score, s_res.end_ref > 0 ? "rise" : "fall");
        else             snprintf(msg, sizeof msg, "Score %u - well done!", s_res.score);
        app_alert(ALERT_PRACTICE, pass ? VIB_SUCCESS : VIB_ERROR, s_res.score, msg);
        save_stats();
        s_sel = s_res.n_seg ? 0 : -1;                        /* preselect the first error / 预先选中第一个错误 */
    }
    send_result();
    s_st = PR_RESULT;
    s_t0 = millis();
}

/* The state machine; call on every main-loop pass. Each state does a little
 * work and returns, so the audio and the UI keep running.
 * 状态机；每次主循环都要调用。每个状态只做一点工作就返回，
 * 从而保证音频和 UI 持续运行。 */
void practice_process(void)
{
    uint32_t now = millis(), ms;
    phrase_ev_t ev;

    switch (s_st) {
    case PR_PREPARE:
        /* Bluetooth: wait until the headset's voice link (SCO) is open
         * 蓝牙：等待耳机的语音链路（SCO）打开 */
        if (engine_route() == ROUTE_BT && g_app.bt_conn != BT_SCO_OPEN && now - s_t0 < SCO_WAIT_MS) break;
        /* Start the reference capture: from now on the engine passes its
         * 16 kHz mono output to feat_push(&s_ref_fs) while it plays.
         * 开始采集参考音：从现在起，引擎在播放时把 16 kHz 单声道输出
         * 传给 feat_push(&s_ref_fs)。 */
        feat_init(&s_ref_fs, s_ref, FEAT_MAX_REF);
        engine_seek_ms(s_start);
        engine_set_ref_tap(&s_ref_fs);
        engine_stop_at(s_end);
        engine_play();
        s_st = PR_LISTEN;
        break;

    case PR_LISTEN:
        /* End not known yet (detected phrase in a part never played before):
         * take the first end-of-phrase event at least 0.5 s in.
         * 终点尚未确定（自动检测的短语位于从未播放过的部分）：
         * 取开始后至少 0.5 s 的第一个短语结束事件。 */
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
        if (now - s_t0 < 350u) break;                       /* let the beep finish / 等提示音结束 */
        /* keep_attempts = 1: a new numbered WAV per attempt (for tuning with
         * abtool on a PC); otherwise ATTEMPT.WAV is overwritten each time.
         * keep_attempts = 1：每次尝试生成一个新的带编号 WAV（用于在 PC 上用
         * abtool 调参）；否则每次都覆盖 ATTEMPT.WAV。 */
        if (g_set.keep_attempts) snprintf(s_attempt, sizeof s_attempt, AB_PRACTICE_DIR "/A%05lu.WAV", (unsigned long)g_app.total_attempts);
        else                     snprintf(s_attempt, sizeof s_attempt, AB_PRACTICE_DIR "/ATTEMPT.WAV");
        feat_init(&s_user_fs, s_user, FEAT_MAX_USER);
        /* Record at most 850 frames x 20 ms = 17 s; stop after
         * end_silence_ms (default 1200 ms) of quiet once speech was heard.
         * HINT: learners who pause mid-sentence get cut off; raise
         * end_silence_ms rather than touching the VAD.
         * 最多录制 850 帧 x 20 ms = 17 s；听到语音后，出现 end_silence_ms
         * （默认 1200 ms）的静音即停止。
         * 提示：在句中停顿的学习者会被截断；应调大 end_silence_ms，而不是改动 VAD。 */
        rec_start(s_attempt, &s_user_fs, FEAT_MAX_USER * FEAT_MS_PER_FRAME, g_set.end_silence_ms, 1);
        s_st = PR_RECORD;
        break;

    case PR_RECORD:
        rec_process();                                      /* mic -> WAV + features / 麦克风 -> WAV + 特征 */
        if (!rec_active()) { s_st = PR_ANALYZE; }
        break;

    case PR_ANALYZE:
        analyse();
        break;

    case PR_RESULT:
        /* Optional hands-free mode: after a clean pass, wait 2.5 s for the
         * user to read the result, then go on to the next phrase.
         * 可选的免手动模式：完全通过后等待 2.5 s 让用户看结果，然后进入下一个短语。 */
        if (g_set.practice_auto_next && s_res.status == CMP_OK && s_res.n_seg == 0 &&
            s_res.score >= g_set.pass_score && now - s_t0 > 2500u)
            practice_next_phrase();
        break;

    case PR_REPLAY_REF:
        if (engine_state() != ENG_PLAYING) s_st = PR_RESULT;
        break;

    case PR_REPLAY_USER:
        if (engine_state() != ENG_PLAYING) {
            engine_open(s_file);                            /* back to the lesson file / 回到课程文件 */
            engine_seek_ms(s_start);
            s_st = PR_RESULT;
        }
        break;

    default:
        break;
    }
}

/* Move the selection through the wrong segments (wraps around).
 * 在错误片段之间移动选择（循环回绕）。 */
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
 * "next" is the line after it.
 * 练习中按 NEXT：有字幕时（A-B 区间除外）跳到下一行字幕，否则跳到当前短语之后
 * 的短语。查找从 s_start + SUB_LEAD_MS 开始，即当前字幕行自身的起点，
 * 所以“下一个”就是它后面的那一行。 */
void practice_next_phrase(void)
{
    if (s_st == PR_IDLE) return;
    sub_t *subs = app_subtitles();
    uint32_t a, b;
    if (subs && s_src != PHRASE_AB && sub_next_cue(subs, s_start + SUB_LEAD_MS, &a, &b)) {
        phrase_from_subtitle(a, b);                          /* next subtitle line / 下一行字幕 */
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
 * find the current phrase again).
 * 练习中按 PREV：跳到上一行字幕，或跳到当前起点之前至少 400 ms 的最近一个
 * 检测到的短语起点（这样不会再次找到当前短语）。 */
void practice_prev_phrase(void)
{
    if (s_st == PR_IDLE) return;
    uint32_t p, a, b;
    sub_t *subs = app_subtitles();
    if (subs && s_src != PHRASE_AB && sub_prev_cue(subs, s_start + SUB_LEAD_MS, &a, &b)) {
        phrase_from_subtitle(a, b);                          /* previous subtitle line / 上一行字幕 */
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
 * RESULT (PR_REPLAY_REF / _USER watch for the end).
 * 播放课程中 [a, b) ms 的部分但不采集特征，然后返回 RESULT
 * （由 PR_REPLAY_REF / _USER 检测播放结束）。 */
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
 * the phrase, hence s_start + ...
 * 重播原声（ORIGINAL）中被选中的错误部分，两侧各带 200 ms 上下文
 * （不早于短语起点）。片段时间是相对于短语的，因此要加上 s_start + ... */
void practice_replay_segment(void)
{
    if (s_st != PR_RESULT || s_sel < 0 || s_sel >= s_res.n_seg) { practice_replay_ref(); return; }
    const cmp_segment_t *g = &s_res.seg[s_sel];
    uint32_t a = s_start + g->ref_start_ms, b = s_start + g->ref_end_ms;
    play_range(a > s_start + 200u ? a - 200u : s_start, b + 200u, PR_REPLAY_REF);
}

/* One-button review of the errors: each call plays the next wrong part,
 * cycling; with no errors, the whole phrase.
 * 单键回顾错误：每次调用循环播放下一个错误部分；没有错误时播放整个短语。 */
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
 * the lesson when it is done.
 * 播放用户自己的尝试（RECORD 期间写入的 WAV）：播放选中的错误部分 ±200 ms
 * （用户侧时间来自 compare.c），或者播放全部。引擎必须打开该 WAV 而不是
 * 课程文件；播放完成后由 PR_REPLAY_USER 重新打开课程文件。 */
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
