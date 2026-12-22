/*
 * subtitle.h -- subtitles / transcripts shown while the audio plays, and
 * used as exact phrase boundaries for practice.
 * subtitle.h -- 字幕/文稿：在音频播放时显示，并在练习（practice）中用作
 * 精确的句子边界。
 *
 * Put a text file with the SAME NAME as the audio next to it:
 * 在音频文件旁边放一个与它同名（SAME NAME）的文本文件：
 *
 *     /English/lesson01.mp3
 *     /English/lesson01.srt     (or .vtt or .lrc)
 *
 * Supported formats (all common, all plain text, UTF-8 or ASCII):
 * 支持的格式（都很常见，都是纯文本，UTF-8 或 ASCII）：
 *
 *   SRT  (SubRip, most video/podcast subtitle tools)
 *        1
 *        00:00:01,200 --> 00:00:03,900
 *        Where is the station?
 *   SRT（SubRip，大多数视频/播客字幕工具使用）。
 *
 *   VTT  (WebVTT, YouTube / browsers): like SRT, "WEBVTT" header, '.' before
 *        the milliseconds, hours optional (01:02.500).
 *   VTT（WebVTT，YouTube/浏览器使用）：与 SRT 类似，但有 "WEBVTT" 文件头，
 *        毫秒前用 '.'，小时可省略（01:02.500）。
 *
 *   LRC  (song lyrics / language-course transcripts)
 *        [00:01.20]Where is the station?
 *        [00:03.90]It's next to the bank.
 *        A line ends where the next one starts. Several time tags on one line
 *        and the [offset:+/-ms] tag are supported.
 *   LRC（歌词/语言课程文稿）：一行在下一行开始处结束。支持一行中有多个
 *        时间标签，以及 [offset:+/-ms] 标签。
 *
 * How it works (pictures: docs/images/subtitle_index.svg, docs/algorithms.md 6):
 * 工作原理（图示：docs/images/subtitle_index.svg，docs/algorithms.md 6）：
 *
 *   1. INDEX. The file is read in small pieces from the main loop
 *      (sub_process(), ~512 bytes per call, so audio never starves). For
 *      every cue only 8 bytes are kept: start, duration (10 ms units) and the
 *      FILE OFFSET of its text. 512 cues = 4 KB of RAM, whatever the length
 *      of the texts.
 *      建立索引（INDEX）。在主循环中分小块读取文件（sub_process()，每次调用
 *      约 512 字节，因此音频不会断流）。每条字幕（cue）只保存 8 字节：起始时间、
 *      时长（以 10 ms 为单位）以及其文本的文件偏移（FILE OFFSET）。无论文本多长，
 *      512 条字幕只占 4 KB RAM。
 *   2. LOOK UP. Cues are sorted by start time, so the cue at the playback
 *      position is found by binary search (9 steps for 512 cues).
 *      查找（LOOK UP）。字幕按起始时间排序，因此用二分查找即可找到播放位置
 *      对应的字幕（512 条字幕只需 9 步）。
 *   3. SHOW. Only when the current cue changes, its text is read from the
 *      file (one small read at the stored offset), cleaned (HTML/ASS tags
 *      removed, lines joined) and folded to ASCII for the 5x7 font: accented
 *      Latin letters lose their accent (e -> e), typographic quotes/dashes
 *      become plain ones, other scripts show as '?'.
 *      显示（SHOW）。只有当前字幕变化时，才从文件中读取其文本（在保存的偏移处
 *      进行一次小读取），进行清理（去掉 HTML/ASS 标签，合并多行），并为 5x7
 *      字体转换为 ASCII：带重音的拉丁字母去掉重音（e -> e），排版用的引号/破折号
 *      变为普通符号，其他文字显示为 '?'。
 *
 *   4. WORDS (practice). sub_words() splits the line into words and gives
 *      every word a time, so practice can say WHICH word sounded wrong:
 *        - exact, if the file has word time tags (karaoke style):
 *            enhanced LRC  [00:12.00]<00:12.00>Where <00:12.40>is <00:12.55>the <00:12.80>station?
 *            WebVTT        Where <00:00:12.400>is <00:00:12.550>the <00:00:12.800>station?
 *          (made on a PC from WhisperX / aeneas output with
 *           tools/subtitles/words_to_lrc.py);
 *        - estimated otherwise: the words share the spoken part of the line
 *          in proportion to their length (letters), plus a little extra
 *          after a comma or full stop. Usually right to about one word.
 *      Words without a tag between tagged ones are estimated between them.
 *      单词（WORDS，用于练习）。sub_words() 把一行拆分成单词并给每个单词一个时间，
 *      这样练习功能就能指出是哪个（WHICH）单词读得不对：
 *        - 若文件带有单词时间标签（卡拉 OK 风格），则时间是精确的（示例见上文；
 *          可在 PC 上用 tools/subtitles/words_to_lrc.py 从 WhisperX / aeneas
 *          的输出生成）；
 *        - 否则为估算值：各单词按其长度（字母数）比例分配该行的说话部分，
 *          逗号或句号之后再加一点额外时间。通常误差在一个单词左右。
 *      位于带标签单词之间的无标签单词，其时间在两者之间估算。
 *
 * Hardware-free (uses afile.h): the same code runs in tests/host.
 * 不依赖硬件（使用 afile.h）：同一份代码也在 tests/host 中运行。
 */
#ifndef SUBTITLE_H
#define SUBTITLE_H

#include "platform.h"
#include "afile.h"

#define SUB_MAX_CUES     512u            /* ~25 min at one line every 3 s / 每 3 秒一行时约 25 分钟 */
#define SUB_TEXT_MAX     120u            /* characters kept for the display / 为显示保留的字符数 */
#define SUB_LINE_MAX     160u            /* longest line handled while indexing / 建索引时可处理的最长行 */
#define SUB_CHUNK        256u            /* bytes read per indexing step / 每个索引步骤读取的字节数 */
#define SUB_LRC_MAX_MS   10000u          /* an LRC line is shown at most 10 s / 一行 LRC 最多显示 10 秒 */

typedef enum { SUB_NONE = 0, SUB_SRT, SUB_VTT, SUB_LRC } sub_format_t;

typedef struct sub_s {
    afile_t      f;
    sub_format_t fmt;
    /* index: two 32-bit words per cue, see subtitle.c pack() */
    /* 索引：每条字幕两个 32 位字，参见 subtitle.c 中的 pack() */
    uint32_t     cue[SUB_MAX_CUES][2];
    uint32_t     n;
    uint32_t     overflow;               /* cues dropped because the index was full / 因索引已满而丢弃的字幕数 */
    /* incremental parser */
    /* 增量解析器 */
    uint32_t     pos;                    /* next byte to read / 下一个要读取的字节 */
    int          done;                   /* whole file indexed / 整个文件已建立索引 */
    char         line[SUB_LINE_MAX];
    uint32_t     line_len, line_off;     /* current line and its file offset / 当前行及其文件偏移 */
    int          srt_state;              /* 0 wait timing, 1 wait text, 2 in text / 0 等待时间行，1 等待文本，2 正在文本中 */
    uint32_t     srt_a, srt_b;           /* timing of the cue being parsed (ms) / 正在解析的字幕的时间（ms） */
    int32_t      lrc_offset_ms;          /* [offset:] tag / [offset:] 标签 */
    uint8_t      chunk[SUB_CHUNK];
    /* display cache */
    /* 显示缓存 */
    int32_t      shown;                  /* cue index whose text is in text[], -1 none / 文本在 text[] 中的字幕序号，-1 表示无 */
    char         text[SUB_TEXT_MAX + 1];
} sub_t;

/* Look for <audio name>.srt / .vtt / .lrc. Returns 0 if one was opened. */
/* 查找 <音频名>.srt / .vtt / .lrc。若打开了其中一个则返回 0。 */
int          sub_open(sub_t *s, const char *audio_path);
void         sub_close(sub_t *s);
int          sub_active(const sub_t *s);          /* a file is open / 已打开一个文件 */
/* Index the next piece of the file; cheap, call from the main loop.
 * Returns 1 while there is more to do.
 * 为文件的下一块建立索引；开销很小，在主循环中调用。
 * 仍有工作要做时返回 1。 */
int          sub_process(sub_t *s);
uint32_t     sub_count(const sub_t *s);

/* Text of the cue showing at ms (ASCII, may be ""), or NULL between cues. */
/* 返回在 ms 时刻显示的字幕文本（ASCII，可能为 ""），两条字幕之间返回 NULL。 */
const char  *sub_text_at(sub_t *s, uint32_t ms);
/* Cue containing ms (or starting within 300 ms after it): 1 + times. */
/* 包含 ms（或在其后 300 ms 内开始）的字幕：返回 1 并给出时间。 */
int          sub_cue_at(const sub_t *s, uint32_t ms, uint32_t *start, uint32_t *end);
/* First cue starting after ms / last cue starting before ms. */
/* 在 ms 之后开始的第一条字幕 / 在 ms 之前开始的最后一条字幕。 */
int          sub_next_cue(const sub_t *s, uint32_t ms, uint32_t *start, uint32_t *end);
int          sub_prev_cue(const sub_t *s, uint32_t ms, uint32_t *start, uint32_t *end);

/* ---- words of a line, with times (practice: "which word was wrong") ---- */
/* ---- 一行中的单词及其时间（练习：“哪个单词读错了”） ---- */
#define SUB_MAX_WORDS    24u             /* more words: the rest share the last / 单词更多时，其余单词共用最后一个 */

typedef struct {
    uint8_t  off, len;                   /* the word in sub_words_t.text / 该单词在 sub_words_t.text 中的位置 */
    uint8_t  exact;                      /* 1: time from a tag, 0: estimated / 1：时间来自标签，0：估算 */
    uint8_t  pad;
    uint32_t start_ms, end_ms;           /* file time; end = next word's start / 文件时间；end = 下一个单词的起始 */
} sub_word_t;

typedef struct {
    char       text[SUB_TEXT_MAX + 1];   /* the line as shown (ASCII, tags removed) / 显示的该行（ASCII，已去除标签） */
    uint8_t    n;                        /* words / 单词数 */
    uint8_t    n_exact;                  /* words with their own time tag / 有自身时间标签的单词数 */
    uint32_t   cue_start_ms, cue_end_ms; /* the subtitle line / 该字幕行 */
    sub_word_t w[SUB_MAX_WORDS];
} sub_words_t;

/* Words of the line showing at ms. Words without a time tag are spread over
 * span_start..span_end (the part where the speaker really talks; pass the
 * cue times if unknown), clipped to the line. Returns 1 if a line was found
 * and it has at least one word. Reads the file (one small read).
 * 返回在 ms 时刻显示的那一行的单词。没有时间标签的单词分布在
 * span_start..span_end 上（说话人真正在说话的部分；若未知则传入字幕时间），
 * 并裁剪到该行范围内。若找到一行且至少有一个单词则返回 1。会读取文件
 * （一次小读取）。 */
int          sub_words(sub_t *s, uint32_t ms, uint32_t span_start, uint32_t span_end, sub_words_t *out);
/* Words whose time overlaps a..b (file ms), by the rule used for marking
 * wrong words: the overlap is at least half the word or 100 ms, or the word
 * contains the middle of a..b. Returns how many; first and last get their range.
 * 时间与 a..b（文件 ms）重叠的单词，判定规则与标记读错单词时相同：重叠部分
 * 至少为该单词的一半或 100 ms，或者该单词包含 a..b 的中点。返回单词个数；
 * first 和 last 给出它们的范围。 */
uint32_t     sub_words_in_range(const sub_words_t *w, uint32_t a, uint32_t b, int *first, int *last);

/* Helpers, public for the tests. */
/* 辅助函数，为测试而公开。 */
int          sub_parse_time(const char *p, const char **end, uint32_t *ms);
uint32_t     sub_fold_ascii(const char *in, uint32_t n, char *out, uint32_t cap);
/* sub_words() without the file: raw = the line as stored in the file (tags
 * included), offset_ms is subtracted from tag times (LRC [offset:]).
 * 不读文件的 sub_words()：raw = 文件中存储的原始行（含标签），
 * offset_ms 会从标签时间中减去（LRC [offset:]）。 */
uint32_t     sub_words_parse(const char *raw, uint32_t n, int32_t offset_ms,
                             uint32_t span_start, uint32_t span_end, sub_words_t *out);

#endif
