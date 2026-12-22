/* vad.c -- see vad.h
 * vad.c —— 见 vad.h */
/*
 * Two independent voice-activity detectors:
 * 两个相互独立的语音活动检测器（VAD）：
 *
 * 1) Offline, on finished feature frames (compare.c, step 1). Each recording
 *    gets its OWN energy threshold from percentiles of its own energy
 *    histogram, so the original (studio, loud) and the attempt (headset,
 *    quiet, room noise) are both cut correctly. vad_trim() then removes the
 *    leading and trailing silence. Energies are feature bytes: 0.5 dB per
 *    step, q = (dB + 100) * 2, so "24" below means 12 dB.
 *    离线检测，作用于已完成的特征帧（compare.c 第 1 步）。每段录音根据它自己
 *    能量直方图的百分位数得到自己的（OWN）能量阈值，因此原声（录音棚，响亮）
 *    和尝试录音（耳机，较轻，有房间噪声）都能被正确切分。然后由 vad_trim()
 *    去除首尾静音。能量用特征字节表示：每级 0.5 dB，q = (dB + 100) * 2，
 *    所以下文的 "24" 表示 12 dB。
 *
 * 2) Live phrase tracker on the playing audio (audio engine, main loop).
 *    20 ms blocks, an adaptive noise floor, and a small state machine that
 *    reports PHRASE_EVT_START / PHRASE_EVT_END. Used for PREV/NEXT by
 *    sentence, gap mode, and to find "the phrase" to practise.
 *    对正在播放的音频进行实时短语跟踪（音频引擎，主循环）。使用 20 ms 的块、
 *    自适应噪声底，以及一个报告 PHRASE_EVT_START / PHRASE_EVT_END 的小状态机。
 *    用于按句 PREV/NEXT、间隔模式（gap mode），以及找到要练习的“短语”。
 *
 * Memory: offline part uses ~0.5 KB of stack (histogram), no statics; the
 * tracker keeps all its state in phrase_tracker_t (< 100 bytes).
 * 内存：离线部分使用约 0.5 KB 栈（直方图），没有静态变量；跟踪器的全部状态
 * 都保存在 phrase_tracker_t 中（< 100 字节）。
 */
#include "vad.h"
#include <math.h>
#include <string.h>

/* ---------------- offline VAD on feature frames ------------------------- */
/* 基于特征帧的离线 VAD */

/* Energy byte at percentile `pct` (0..100) of n frames, via a histogram:
 * the smallest q such that more than n * pct / 100 frames are <= q.
 * 用直方图求 n 帧中第 `pct`（0..100）百分位的能量字节：
 * 即满足“多于 n * pct / 100 帧 <= q”的最小 q。 */
static uint8_t percentile(const feat_frame_t *f, uint32_t n, uint32_t pct)
{
    uint16_t hist[256];
    memset(hist, 0, sizeof hist);
    for (uint32_t i = 0; i < n; i++) hist[f[i].energy]++;
    uint32_t target = (n * pct) / 100u, acc = 0;
    for (uint32_t q = 0; q < 256u; q++) {
        acc += hist[q];
        if (acc > target) return (uint8_t)q;
    }
    return 255;
}

/*
 * Speech/silence energy threshold for one recording (feature-byte units).
 *   noise = 10th percentile (the quiet parts), peak = 95th (loud speech,
 *   ignoring the top 5 % of clicks and plosive bursts).
 *   Normal case: thr = max(noise + 12 dB, peak - 35 dB, -60 dB), <= 254.
 *     "noise + 12 dB" must be clearly above the floor; "peak - 35 dB" stops a
 *     very quiet floor (digital silence) from making breaths count as speech.
 *   Less than 12 dB between them: the recording is either all speech (a
 *   tightly cut phrase: threshold just under the floor, so everything counts)
 *   or all silence (peak below -50 dB: 255, so nothing counts).
 * Returns 255 for n == 0.
 * 一段录音的语音/静音能量阈值（单位为特征字节）。
 *   noise = 第 10 百分位（安静部分），peak = 第 95 百分位（响亮的语音，
 *   忽略最高 5 % 的咔嗒声和爆破音冲击）。
 *   一般情况：thr = max(noise + 12 dB, peak - 35 dB, -60 dB)，且 <= 254。
 *     "noise + 12 dB" 必须明显高于噪声底；"peak - 35 dB" 防止极安静的噪声底
 *     （数字静音）把呼吸声也算作语音。
 *   两者相差不到 12 dB：录音要么全是语音（切得很紧的短语：阈值略低于噪声底，
 *   于是全部算作语音），要么全是静音（peak 低于 -50 dB：返回 255，全都不算）。
 * n == 0 时返回 255。
 */
uint8_t vad_threshold(const feat_frame_t *f, uint32_t n)
{
    if (n == 0) return 255;
    int noise = percentile(f, n, 10);
    int peak  = percentile(f, n, 95);
    int floor_q = FEAT_DB_TO_Q(-60.0f);
    if (peak - noise < 24) {                    /* < 12 dB dynamic range / 动态范围 < 12 dB */
        /* all speech (tightly cut phrase) or all silence
         * 全是语音（切得很紧的短语）或全是静音 */
        return (uint8_t)(peak > FEAT_DB_TO_Q(-50.0f) ? AB_MAX(noise - 2, floor_q) : 255);
    }
    int thr = AB_MAX(noise + 24, peak - 70);    /* noise + 12 dB, peak - 35 dB  */
    thr = AB_MAX(thr, floor_q);
    return (uint8_t)AB_MIN(thr, 254);
}
/* HINT: if "No voice heard" appears although the user spoke, print noise,
 * peak and thr for the attempt: a noisy room can lift the 10th percentile
 * so that noise + 12 dB is above soft speech. Lowering 24 (12 dB) makes the
 * VAD more sensitive but also lets background noise count as speech.
 * 提示：如果用户说了话却出现 "No voice heard"（未听到声音），请打印这次尝试的
 * noise、peak 和 thr：嘈杂的房间会抬高第 10 百分位，使 noise + 12 dB 高于
 * 轻声说话的音量。调小 24（12 dB）会让 VAD 更灵敏，但也会让背景噪声被算作语音。 */

int vad_is_speech(const feat_frame_t *f, uint8_t thr) { return f->energy >= thr; }

/* speech onset needs 3 of 5 frames above threshold, to ignore clicks
 * 语音起始需要 5 帧中有 3 帧高于阈值，以忽略咔嗒声 */
/* Looks at frames i, i+dir, ..., i+4*dir (dir = +1 forward for the start,
 * -1 backward for the end). Frames past either edge are not counted, so
 * near the edges fewer than 5 frames are available.
 * 检查帧 i, i+dir, ..., i+4*dir（找起点时 dir = +1 向前，找终点时 -1 向后）。
 * 超出两端的帧不计入，因此靠近边缘时可用的帧少于 5 个。 */
static int dense(const feat_frame_t *f, uint32_t n, uint32_t i, int dir, uint8_t thr)
{
    int hits = 0;
    for (int k = 0; k < 5; k++) {
        int64_t idx = (int64_t)i + (int64_t)dir * k;
        if (idx < 0 || idx >= (int64_t)n) break;
        hits += f[idx].energy >= thr;
    }
    return hits >= 3;
}

/*
 * Find the speech region [*start, *end) of n frames.
 * Start: first frame that is above thr AND begins a dense run (3 of the next
 * 5 frames, i.e. 60 of 100 ms). End: the same, searching backwards. Then a
 * 2-frame (40 ms) margin is added on each side, so soft onsets and endings
 * (an "h", a fading vowel) are kept. Returns 0 if no speech was found.
 * 在 n 帧中找出语音区域 [*start, *end)。
 * 起点：第一个高于 thr 并且（AND）开始一段密集区的帧（接下来 5 帧中有 3 帧，
 * 即 100 ms 中有 60 ms）。终点：同样方法，向后搜索。然后两侧各加 2 帧（40 ms）
 * 余量，以保留轻柔的起始和结尾（如 "h" 音、逐渐减弱的元音）。
 * 没有找到语音时返回 0。
 */
int vad_trim(const feat_frame_t *f, uint32_t n, uint8_t thr, uint32_t *start, uint32_t *end)
{
    uint32_t s = 0, e = n;
    while (s < n && !(f[s].energy >= thr && dense(f, n, s, +1, thr))) s++;
    if (s >= n) return 0;
    while (e > s && !(f[e - 1u].energy >= thr && dense(f, n, e - 1u, -1, thr))) e--;
    if (e <= s) return 0;
    s = s >= 2u ? s - 2u : 0u;                  /* 40 ms margin each side / 两侧各留 40 ms 余量 */
    e = AB_MIN(e + 2u, n);
    *start = s;
    *end = e;
    return 1;
}

/* ---------------- live phrase tracker ----------------------------------- */
/* 实时短语跟踪器 */

/* Reset the tracker for a stream at fs samples/s. All timing tunables are in
 * 20 ms blocks. HINT: min_pause decides what counts as "end of sentence";
 * raise it (e.g. 25 = 500 ms) for slow speakers whose phrases get split,
 * lower it if several sentences come out as one phrase. margin_db is how far
 * above the noise floor counts as speech (raise it for music beds).
 * 为采样率 fs（样本/秒）的音频流复位跟踪器。所有时间类可调参数都以 20 ms 块
 * 为单位。提示：min_pause 决定什么算“句子结束”；说话慢的人短语被切开时调大它
 * （例如 25 = 500 ms），多个句子被合成一个短语时调小它。margin_db 表示高出
 * 噪声底多少才算语音（有背景音乐时调大）。 */
void phrase_init(phrase_tracker_t *pt, uint32_t fs)
{
    memset(pt, 0, sizeof *pt);
    pt->fs = fs;
    pt->block = fs / 50u;
    pt->noise_db = -60.0f;
    pt->min_pause = 15;          /* 300 ms of quiet ends a phrase / 300 ms 安静即结束一个短语 */
    pt->min_phrase = 25;         /* 500 ms minimum phrase / 短语最短 500 ms */
    pt->max_phrase = 600;        /* 12 s: matches FEAT_MAX_REF / 12 s：与 FEAT_MAX_REF 一致 */
    pt->margin_db = 12.0f;
}

/* After a seek: continue at sample `pos`, forget the partial block and the
 * current phrase. The noise floor is kept (same file, same recording).
 * 跳转之后：从采样 `pos` 继续，丢弃未满的块和当前短语。
 * 噪声底保留（同一文件、同一录音）。 */
void phrase_set_pos(phrase_tracker_t *pt, uint64_t pos)
{
    pt->pos = pos;
    pt->acc = 0.0f;
    pt->acc_n = 0;
    pt->in_speech = 0;
    pt->run_loud = pt->run_quiet = pt->speech_blocks = 0;
}

/* Append an event if there is room; events beyond `max` are dropped.
 * 有空间时追加一个事件；超过 `max` 的事件被丢弃。 */
static int push_evt(phrase_evt_t *e, int *n, int max, uint8_t type, uint64_t pos)
{
    if (*n >= max) return 0;
    e[*n].type = type;
    e[*n].pos = pos;
    (*n)++;
    return 1;
}

/*
 * One 20 ms block of level `db` (dBFS), starting at sample block_pos.
 * State machine:
 *   not in speech: 3 loud blocks in a row (60 ms) -> START, dated 100 ms
 *                  before the first loud block;
 *   in speech:     END when there were >= min_pause quiet blocks (300 ms)
 *                  and the phrase has lasted >= min_phrase blocks (500 ms,
 *                  counting the quiet ones); END is dated 100 ms after the
 *                  quiet began, so the fading end is included.
 *                  Or forced END after max_phrase blocks (12 s); if it is
 *                  still loud, a new phrase STARTs at once.
 * 处理一个电平为 `db`（dBFS）、从采样 block_pos 开始的 20 ms 块。
 * 状态机：
 *   不在语音中：连续 3 个响亮块（60 ms）-> START，时间记为第一个响亮块之前 100 ms；
 *   在语音中：  已有 >= min_pause 个安静块（300 ms）且短语已持续 >= min_phrase
 *               个块（500 ms，包括安静块）时 -> END；END 时间记为安静开始后
 *               100 ms，以包含逐渐减弱的结尾。
 *               或者在 max_phrase 个块（12 s）后强制 END；如果此时仍然响亮，
 *               立即开始（START）一个新短语。
 */
static void on_block(phrase_tracker_t *pt, float db, uint64_t block_pos,
                     phrase_evt_t *evts, int *ne, int max)
{
    /* noise floor: falls fast, rises slowly (0.05 dB per block = 2.5 dB/s)
     * 噪声底：下降快，上升慢（每块 0.05 dB = 2.5 dB/s） */
    /* Falling: one-pole filter, 30 % of the way to the new level per block.
     * Rising: a fixed slow creep, so speech (which is above the floor) does
     * not drag the floor up, but a louder background is learned in seconds.
     * 下降：单极点滤波器，每块向新电平靠近 30 %。
     * 上升：固定的缓慢爬升，使语音（高于噪声底）不会把噪声底拉高，
     * 但更响的背景声会在几秒内被学习到。 */
    if (db < pt->noise_db) pt->noise_db = 0.7f * pt->noise_db + 0.3f * db;
    else                   pt->noise_db += 0.05f;
    if (pt->noise_db < -90.0f) pt->noise_db = -90.0f;

    /* Speech threshold: floor + margin, but never below -55 dBFS, so in
     * digital silence the faint tail of a reverb is not "speech".
     * 语音阈值：噪声底 + 余量，但绝不低于 -55 dBFS，这样在数字静音中，
     * 混响的微弱尾音不会被当成“语音”。 */
    float thr = pt->noise_db + pt->margin_db;
    if (thr < -55.0f) thr = -55.0f;
    int loud = db > thr;

    /* Run lengths of consecutive loud / quiet blocks, and where each run
     * began (in samples).
     * 连续响亮/安静块的游程长度，以及每段游程的起点（以采样计）。 */
    if (loud) {
        if (pt->run_loud == 0) pt->loud_start = block_pos;
        pt->run_loud++;
        pt->run_quiet = 0;
    } else {
        if (pt->run_quiet == 0) pt->quiet_start = block_pos;
        pt->run_quiet++;
        pt->run_loud = 0;
    }

    if (!pt->in_speech) {
        if (pt->run_loud >= 3u) {                      /* 60 ms of sound: phrase starts / 有 60 ms 声音：短语开始 */
            pt->in_speech = 1;
            pt->speech_blocks = pt->run_loud;
            /* start 100 ms early so the first consonant is not cut
             * 提前 100 ms 开始，以免截掉第一个辅音 */
            uint64_t back = (uint64_t)pt->block * 5u;
            pt->phrase_start = pt->loud_start > back ? pt->loud_start - back : 0u;
            push_evt(evts, ne, max, PHRASE_EVT_START, pt->phrase_start);
        }
        return;
    }

    pt->speech_blocks++;                               /* phrase length so far, quiet included / 目前的短语长度，包括安静块 */
    int long_pause = pt->run_quiet >= pt->min_pause && pt->speech_blocks >= pt->min_phrase;
    int too_long   = pt->speech_blocks >= pt->max_phrase;
    if (long_pause || too_long) {
        uint64_t end = long_pause ? pt->quiet_start + (uint64_t)pt->block * 5u : block_pos;
        push_evt(evts, ne, max, PHRASE_EVT_END, end);
        pt->in_speech = 0;
        pt->speech_blocks = 0;
        if (too_long && loud) {                        /* speech continues: new phrase / 语音仍在继续：开始新短语 */
            pt->in_speech = 1;
            pt->phrase_start = block_pos;
            push_evt(evts, ne, max, PHRASE_EVT_START, block_pos);
        }
    }
}

/*
 * Feed n mono samples (any block size, any rate given to phrase_init).
 * Every `block` samples (20 ms) the mean-square level is turned into dBFS
 * and passed to on_block(). Event positions are absolute sample indices
 * (pt->pos counts all samples fed since the last phrase_set_pos); the
 * caller converts them to ms. Returns the number of events written (<= max).
 * 送入 n 个单声道采样（任意块大小，采样率为传给 phrase_init 的值）。
 * 每 `block` 个采样（20 ms）把均方电平换算成 dBFS 并传给 on_block()。
 * 事件位置是绝对采样索引（pt->pos 统计自上次 phrase_set_pos 以来送入的全部
 * 采样）；由调用者换算成毫秒。返回写入的事件数（<= max）。
 */
int phrase_feed(phrase_tracker_t *pt, const int16_t *x, uint32_t n,
                phrase_evt_t *evts, int max_evts)
{
    int ne = 0;
    for (uint32_t i = 0; i < n; i++) {
        float v = (float)x[i] * (1.0f / 32768.0f);
        pt->acc += v * v;
        if (++pt->acc_n == pt->block) {
            /* block_pos = sample index of the block's FIRST sample (the
             * block may have begun in the previous call).
             * block_pos = 该块第一个（FIRST）采样的索引（该块可能始于上一次调用）。 */
            float db = 10.0f * log10f(pt->acc / (float)pt->block + 1e-10f);
            on_block(pt, db, pt->pos + i + 1u - pt->block, evts, &ne, max_evts);
            pt->acc = 0.0f;
            pt->acc_n = 0;
        }
    }
    pt->pos += n;
    return ne;
}
