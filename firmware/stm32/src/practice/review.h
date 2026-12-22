/*
 * review.h -- "Review": which phrases should I practise again today?
 * review.h —— "复习"（Review）：今天应该再练习哪些短语？
 *
 * Every practice attempt is already logged in /AUDIOBUDDY/stats.csv (file,
 * phrase position, score, date). This module reads that log and applies the
 * LEITNER spaced-repetition rule (the paper flash-card box system, picture:
 * docs/images/review_leitner.svg):
 * 每次练习都已记录在 /AUDIOBUDDY/stats.csv 中（文件、短语位置、得分、日期）。
 * 本模块读取该日志并应用莱特纳（LEITNER）间隔重复规则（即纸质抽认卡分盒
 * 系统，图示：docs/images/review_leitner.svg）：
 *
 *   - every phrase has a "box" = how many times in a row it was PASSED
 *     (score >= pass_score and no wrong parts, as on the device). A failed
 *     attempt puts it back in box 0.
 *     每条短语都有一个"盒"（box）= 连续通过（PASSED）的次数（与设备上的
 *     判定相同：score >= pass_score 且没有错误部分）。一次失败会把它放回
 *     0 号盒。
 *   - box 0 is due again at once, box 1 after 1 day, box 2 after 2 days,
 *     box 3 after 4 days, box 4 after 8 days... (interval doubles).
 *     0 号盒立即到期，1 号盒 1 天后，2 号盒 2 天后，3 号盒 4 天后，
 *     4 号盒 8 天后……（间隔逐次翻倍）。
 *   - Review lists the due phrases, weakest box first, then lowest score.
 *     复习列出到期的短语，盒号最低的排在前面，其次按得分从低到高。
 *
 * So a phrase you keep getting wrong comes back every session, and one you
 * know well only now and then: practice time goes where it is needed.
 * 因此总是出错的短语每次都会出现，而掌握得好的短语只是偶尔出现：
 * 练习时间花在最需要的地方。
 *
 * The log can be long (thousands of lines), so it is read in small steps from
 * the main loop (review_step()) and summarised in a fixed table of
 * REVIEW_TABLE phrases; when the table is full the best-known phrase is
 * dropped. Only a 16-character name and the log position of each phrase
 * are kept; the full path is read back when the user picks one.
 * 日志可能很长（数千行），因此由主循环分小步读取（review_step()），并汇总到
 * 一个固定大小、可容纳 REVIEW_TABLE 条短语的表中；表满时丢弃掌握得最好的
 * 短语。每条短语只保存 16 个字符的名称和它在日志中的位置；用户选中某条时
 * 再读回完整路径。
 *
 * Hardware-free (afile.h), tested in tests/host.
 * 不依赖硬件（afile.h），在 tests/host 中测试。
 */
#ifndef REVIEW_H
#define REVIEW_H

#include "platform.h"
#include "afile.h"

#define REVIEW_TABLE   32u              /* phrases tracked while reading the log / 读取日志时跟踪的短语数 */
#define REVIEW_MAX     16u              /* due phrases shown                     / 显示的到期短语数 */
#define REVIEW_MAX_BOX 7u

typedef struct {
    uint32_t key;                       /* hash of the file path                 / 文件路径的哈希值 */
    uint32_t start_ms;                  /* phrase position in the file           / 短语在文件中的位置 */
    uint16_t len_ms;
    uint16_t last_day;                  /* days since 2000-01-01                 / 自 2000-01-01 起的天数 */
    uint8_t  last_score, best_score;
    uint8_t  box;                       /* Leitner box = passes in a row         / 莱特纳盒号 = 连续通过次数 */
    uint8_t  attempts;
    uint32_t line_off;                  /* newest log line, to recover the path  / 最新的日志行，用于找回路径 */
    char     name[16];                  /* file name for the list (shortened)    / 列表中显示的文件名（截短） */
} review_item_t;

typedef struct {
    afile_t       f;
    int           busy, done;
    uint32_t      pos, line_off, line_len;
    char          line[192];
    uint8_t       chunk[128];
    uint16_t      today;
    uint8_t       pass_score;
    review_item_t item[REVIEW_TABLE];
    uint32_t      n;
    uint8_t       due[REVIEW_MAX];      /* indexes into item[], most urgent first / item[] 的下标，最紧急的在前 */
    uint32_t      n_due;
} review_t;

/* Days since 2000-01-01 for a calendar date (valid 2000..2178). */
/* 某个日历日期距 2000-01-01 的天数（适用于 2000..2178 年）。 */
uint16_t review_day_number(uint32_t year, uint32_t month, uint32_t day);
/* Days until a phrase in this box is due again: 0, 1, 2, 4, 8 ... */
/* 该盒中的短语再次到期还需的天数：0, 1, 2, 4, 8 …… */
uint32_t review_interval_days(uint8_t box);

/* Start reading the log. Returns 0 if it could be opened. */
/* 开始读取日志。能打开时返回 0。 */
int  review_begin(review_t *r, const char *stats_path, uint16_t today, uint8_t pass_score);
/* Read the next piece; returns 1 while busy, 0 when the due list is ready. */
/* 读取下一段；仍在进行时返回 1，到期列表就绪时返回 0。 */
int  review_step(review_t *r);
/* Full path of item i (reads its log line again). 0 = ok. */
/* 第 i 项的完整路径（重新读取其日志行）。0 = 成功。 */
int  review_item_path(const char *stats_path, const review_item_t *it, char *out, uint32_t cap);

#endif
