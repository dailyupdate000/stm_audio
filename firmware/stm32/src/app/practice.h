/*
 * practice.h -- shadowing practice: listen -> repeat -> see what was wrong.
 *
 *   LISTEN     the current phrase of the file is played (at the chosen speed)
 *   YOUR TURN  beep + double vibration
 *   RECORD     the user repeats it; stops by itself after a short silence
 *   ANALYZE    compare (practice/compare.c), ~100-300 ms
 *   RESULT     score, timeline with the wrong parts, list of segments
 *
 * practice.h —— 影子跟读（shadowing）练习：听 -> 复述 -> 查看哪里不对。
 *   LISTEN     播放文件中的当前短语（按所选速度）
 *   YOUR TURN  提示音 + 两次振动
 *   RECORD     用户复述；短暂静音后自动停止
 *   ANALYZE    比较（practice/compare.c），约 100-300 ms
 *   RESULT     得分、标出错误部分的时间轴、片段列表
 *
 * From RESULT the user can: replay each wrong part of the original, listen
 * to their own attempt, retry, or go to the next phrase, and switch between
 * the WORDS view (what was wrong) and the MELODY view (intonation: the pitch
 * contours of the original and of the user, and whether the sentence ending
 * should rise or fall). If Bluetooth is the output, the headset is switched
 * to HFP (needed for its microphone) during practice and back to A2DP after.
 * 在 RESULT 状态下，用户可以：重放原音中每个错误部分、听自己的录音、重试或进入
 * 下一个短语，并可在 WORDS 视图（哪些词不对）和 MELODY 视图（语调：原音与用户的
 * 音高曲线，以及句末应上扬还是下降）之间切换。如果输出为蓝牙，练习期间耳机切换
 * 到 HFP（使用其麦克风所必需），练习结束后切回 A2DP。
 *
 * Which part of the file is "the phrase"? (picture: docs/images/phrase_choice.svg)
 *   1. an A-B range, if one is set (the user chose it exactly);
 *   2. otherwise the subtitle line at the current position, if the file has
 *      subtitles (exact sentence boundaries written by a person);
 *   3. otherwise the phrase found by the pause detector (practice/vad.c).
 * NEXT / PREV move by subtitle line or by detected phrase in the same way.
 * Review (practice/review.h) starts practice on an exact logged range.
 * 文件中的哪一段算作"短语"？（示意图：docs/images/phrase_choice.svg）
 *   1. 若设置了 A-B 区间，则取该区间（用户精确选定）；
 *   2. 否则，若文件有字幕，取当前位置的字幕行（由人工写定的精确句子边界）；
 *   3. 否则，取停顿检测器（practice/vad.c）找到的短语。
 * NEXT / PREV 以同样方式按字幕行或检测到的短语移动。
 * 复习（practice/review.h）在记录下的精确区间上启动练习。
 */
#ifndef PRACTICE_H
#define PRACTICE_H

#include <stdint.h>
#include "compare.h"
#include "subtitle.h"

typedef enum {
    PR_IDLE = 0, PR_PREPARE, PR_LISTEN, PR_YOURTURN, PR_RECORD, PR_ANALYZE,
    PR_RESULT, PR_REPLAY_REF, PR_REPLAY_USER
} pr_state_t;

typedef enum { PHRASE_AUTO = 0, PHRASE_SUBTITLE, PHRASE_AB, PHRASE_REVIEW } phrase_src_t;
typedef enum { PRV_WORDS = 0, PRV_MELODY } pr_view_t;

void                practice_start(void);         /* on the phrase at the current position / 针对当前位置的短语 */
void                practice_start_range(uint32_t start_ms, uint32_t end_ms, phrase_src_t src);
phrase_src_t        practice_phrase_source(void);
pr_view_t           practice_view(void);
void                practice_toggle_view(void);   /* result: words <-> melody / 结果页：词语 <-> 语调 */
void                practice_stop(void);          /* back to normal playback / 回到普通播放 */
void                practice_process(void);       /* main loop / 主循环中调用 */
pr_state_t          practice_state(void);
const char         *practice_state_text(void);
const cmp_result_t *practice_result(void);        /* valid in PR_RESULT / 在 PR_RESULT 状态下有效 */
int                 practice_selected(void);      /* selected segment, -1 = none / 当前选中的片段，-1 = 无 */
void                practice_select(int delta);
void                practice_retry(void);
void                practice_next_phrase(void);
void                practice_prev_phrase(void);
void                practice_replay_ref(void);    /* whole reference phrase / 整个参考短语 */
void                practice_replay_segment(void);/* selected wrong part (reference) / 选中的错误部分（参考原音） */
void                practice_replay_next_error(void);
void                practice_listen_self(void);   /* own attempt (selected part or all) / 自己的录音（选中部分或全部） */
void                practice_phrase(uint32_t *start_ms, uint32_t *end_ms);
void                practice_send_last_result(void); /* to the phone app again (it just connected) / 再次发送给手机 App（它刚连接上） */

/* Which WORDS were wrong (valid in PR_RESULT). Needs a subtitle line that
 * covers the phrase: the line's words get times (exact from word time tags,
 * else estimated, see subtitle.h) and every MISMATCH / MISSING segment marks
 * the words it overlaps. NULL when the phrase has no subtitle words; the
 * timeline is shown instead.
 * 哪些词说错了（在 PR_RESULT 状态下有效）。需要一条覆盖该短语的字幕行：该行的
 * 每个词获得时间（有逐词时间标签时取精确值，否则估算，见 subtitle.h），每个
 * MISMATCH / MISSING 片段标记与其重叠的词。短语没有字幕词时返回 NULL，改为显示
 * 时间轴。 */
const sub_words_t  *practice_words(void);
uint8_t             practice_word_bad(int k);     /* 0 ok, 1..3 severity / 0 正确，1..3 严重程度 */
/* Words covered by segment seg: 1 + first/last index, 0 if none (EXTRA).
 * 片段 seg 覆盖的词：返回 1 并给出首/尾索引；若没有（EXTRA）返回 0。 */
int                 practice_segment_words(int seg, int *first, int *last);

#endif
