/*
 * subtitle.c -- SRT / VTT / LRC index, lookup and display text.
 * The overall idea is in subtitle.h; each step is explained where it happens.
 * subtitle.c —— SRT / VTT / LRC 字幕的索引、查找和显示文本。
 * 总体思路见 subtitle.h；每一步都在其发生处加以说明。
 */
#include "subtitle.h"
#include <string.h>
#include <stdlib.h>

/* ------------------------------------------------------------ the index --
 * One cue = two 32-bit words, so 512 cues fit in 4 KB:
 *
 *   word 0:  start in 10 ms units (24 bits, up to 46 h) | duration bits 0..7
 *   word 1:  file offset of the text (24 bits, 16 MB)   | duration bits 8..15
 *
 * Duration is in 10 ms units (up to 655 s). Duration 0 means "until the
 * next cue starts" (LRC has no end times), capped at SUB_LRC_MAX_MS.
 *
 * ---- 索引 ----
 * 一条字幕（cue）= 两个 32 位字，因此 512 条字幕可放进 4 KB：
 *   字 0：起始时间，单位 10 ms（24 位，最长 46 h）| 时长第 0..7 位
 *   字 1：文本在文件中的偏移（24 位，16 MB）       | 时长第 8..15 位
 * 时长单位为 10 ms（最长 655 s）。时长为 0 表示"直到下一条字幕开始"
 * （LRC 没有结束时间），上限为 SUB_LRC_MAX_MS。 */
static void pack(uint32_t *w, uint32_t start_ms, uint32_t dur_ms, uint32_t off)
{
    uint32_t s = start_ms / 10u, d = dur_ms / 10u;
    if (s > 0xFFFFFFu) s = 0xFFFFFFu;
    if (d > 0xFFFFu) d = 0xFFFFu;
    w[0] = s | ((d & 0xFFu) << 24);
    w[1] = (off & 0xFFFFFFu) | ((d >> 8) << 24);
}
static uint32_t cue_start(const sub_t *s, uint32_t i) { return (s->cue[i][0] & 0xFFFFFFu) * 10u; }
static uint32_t cue_off(const sub_t *s, uint32_t i)   { return s->cue[i][1] & 0xFFFFFFu; }
static uint32_t cue_dur(const sub_t *s, uint32_t i)   { return ((s->cue[i][0] >> 24) | ((s->cue[i][1] >> 24) << 8)) * 10u; }

static uint32_t cue_end(const sub_t *s, uint32_t i)
{
    uint32_t a = cue_start(s, i), d = cue_dur(s, i);
    if (d) return a + d;
    uint32_t e = a + SUB_LRC_MAX_MS;                        /* LRC: until the next line / LRC：持续到下一行 */
    if (i + 1u < s->n && cue_start(s, i + 1u) < e) e = cue_start(s, i + 1u);
    return e;
}

/* Insert keeping the start times sorted. Subtitle files are nearly always in
 * order, so this is an append; LRC lines with several time tags (a chorus
 * that repeats) arrive out of order and are moved into place.
 * 插入时保持起始时间有序。字幕文件几乎总是按顺序排列的，所以这通常只是追加；
 * 带有多个时间标签的 LRC 行（重复的副歌）会乱序到达，需移动到正确位置。 */
static void add_cue(sub_t *s, uint32_t start_ms, uint32_t end_ms, uint32_t off)
{
    if (s->n >= SUB_MAX_CUES) { s->overflow++; return; }
    uint32_t i = s->n;
    while (i > 0 && cue_start(s, i - 1u) > start_ms) i--;
    if (i < s->n) memmove(&s->cue[i + 1u], &s->cue[i], (s->n - i) * sizeof s->cue[0]);
    pack(s->cue[i], start_ms, end_ms > start_ms ? end_ms - start_ms : 0u, off);
    s->n++;
}

/* ------------------------------------------------------- time stamps --
 * Accepts  h:mm:ss,mmm  h:mm:ss.mmm  mm:ss.xx  mm:ss  (SRT, VTT and LRC).
 * The fraction may have 1..3 digits: ".5" = 500 ms, ".25" = 250 ms.
 * ---- 时间戳 ----
 * 接受 h:mm:ss,mmm  h:mm:ss.mmm  mm:ss.xx  mm:ss（SRT、VTT 和 LRC）。
 * 小数部分可为 1..3 位：".5" = 500 ms，".25" = 250 ms。 */
int sub_parse_time(const char *p, const char **end, uint32_t *ms)
{
    uint32_t g[3] = { 0, 0, 0 }, ng = 0, frac = 0;
    while (*p == ' ' || *p == '\t') p++;
    for (;;) {
        if (*p < '0' || *p > '9') return 0;
        uint32_t v = 0;
        while (*p >= '0' && *p <= '9') v = v * 10u + (uint32_t)(*p++ - '0');
        g[ng++] = v;
        if (*p == ':' && ng < 3u) { p++; continue; }
        break;
    }
    if (ng < 2u) return 0;
    if (*p == ',' || *p == '.') {
        p++;
        uint32_t digits = 0, scale = 100u;
        while (*p >= '0' && *p <= '9') {
            if (digits < 3u) { frac += (uint32_t)(*p - '0') * scale; scale /= 10u; }
            digits++; p++;
        }
    }
    uint32_t h = ng == 3u ? g[0] : 0u, m = g[ng - 2u], sec = g[ng - 1u];
    *ms = ((h * 60u + m) * 60u + sec) * 1000u + frac;
    if (end) *end = p;
    return 1;
}

/* ----------------------------------------------------- line handlers -- */
/* ---- 行处理函数 ---- */
static void srt_line(sub_t *s, const char *l, uint32_t len, uint32_t off)
{
    const char *arrow = strstr(l, "-->");
    if (arrow) {                                            /* timing line / 时间行 */
        uint32_t a, b;
        if (sub_parse_time(l, 0, &a) && sub_parse_time(arrow + 3, 0, &b)) {
            s->srt_a = a; s->srt_b = b; s->srt_state = 1;
        }
        return;
    }
    if (s->srt_state == 1) {                                /* first text line of the cue / 该条字幕的第一行文本 */
        if (len) { add_cue(s, s->srt_a, s->srt_b, off); s->srt_state = 2; }
        else s->srt_state = 0;                              /* empty cue / 空字幕 */
    } else if (s->srt_state == 2 && !len) {
        s->srt_state = 0;                                   /* blank line ends the cue / 空行结束该条字幕 */
    }
    /* state 0: cue numbers, "WEBVTT", NOTE blocks... are ignored */
    /* 状态 0：字幕序号、"WEBVTT"、NOTE 块等都被忽略 */
}

static void lrc_line(sub_t *s, const char *l, uint32_t off)
{
    uint32_t t[8], nt = 0;
    const char *p = l;
    while (*p == '[') {
        const char *close = strchr(p, ']');
        if (!close) break;
        uint32_t ms;
        const char *e;
        if (sub_parse_time(p + 1, &e, &ms) && e == close) {
            if (nt < 8u) t[nt++] = ms;
        } else if (!strncmp(p + 1, "offset:", 7)) {
            s->lrc_offset_ms = (int32_t)strtol(p + 8, 0, 10);
        }                                                   /* [ar:..] [ti:..]: metadata / 元数据 */
        p = close + 1;
    }
    for (uint32_t k = 0; k < nt; k++) {
        /* LRC convention: a positive offset makes the lines appear EARLIER */
        /* LRC 约定：正的 offset 使歌词行提前（EARLIER）出现 */
        int32_t st = (int32_t)t[k] - s->lrc_offset_ms;
        add_cue(s, st > 0 ? (uint32_t)st : 0u, 0u, off + (uint32_t)(p - l));
    }
}

static void handle_line(sub_t *s)
{
    char *l = s->line;
    uint32_t len = s->line_len, off = s->line_off;
    l[len] = 0;
    if (len && l[len - 1u] == '\r') l[--len] = 0;
    if (off == 0 && len >= 3 && (uint8_t)l[0] == 0xEF && (uint8_t)l[1] == 0xBB && (uint8_t)l[2] == 0xBF) {
        l += 3; len -= 3; off += 3;                         /* UTF-8 byte order mark / UTF-8 字节序标记（BOM） */
    }
    if (s->fmt == SUB_LRC) lrc_line(s, l, off);
    else srt_line(s, l, len, off);
}

/* ------------------------------------------------------------- public -- */
/* ---- 公共接口 ---- */
int sub_open(sub_t *s, const char *audio_path)
{
    static const char *const ext[] = { ".srt", ".vtt", ".lrc" };
    static const sub_format_t fmt[] = { SUB_SRT, SUB_VTT, SUB_LRC };
    char path[160];
    memset(s, 0, sizeof *s);
    s->shown = -1;
    size_t n = strlen(audio_path);
    if (n + 5u > sizeof path) return -1;
    memcpy(path, audio_path, n + 1u);
    char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (dot && (!slash || dot > slash)) *dot = 0;           /* strip ".mp3" / 去掉 ".mp3" */
    size_t base = strlen(path);
    for (unsigned k = 0; k < 3; k++) {
        strcpy(path + base, ext[k]);
        if (afile_open(&s->f, path, AFILE_READ) == 0) { s->fmt = fmt[k]; return 0; }
    }
    return -1;
}

void sub_close(sub_t *s)
{
    if (s->fmt != SUB_NONE) afile_close(&s->f);
    s->fmt = SUB_NONE;
    s->n = 0;
    s->shown = -1;
}

int      sub_active(const sub_t *s) { return s->fmt != SUB_NONE; }
uint32_t sub_count(const sub_t *s)  { return s->n; }

int sub_process(sub_t *s)
{
    if (s->fmt == SUB_NONE || s->done) return 0;
    int32_t got = afile_read(&s->f, s->chunk, SUB_CHUNK);
    if (got <= 0) {                                         /* end of file / 文件结束 */
        if (s->line_len) handle_line(s);
        s->done = 1;
        return 0;
    }
    for (int32_t i = 0; i < got; i++) {
        char c = (char)s->chunk[i];
        if (c == '\n') {
            handle_line(s);
            s->line_len = 0;
            s->line_off = s->pos + (uint32_t)i + 1u;
        } else if (s->line_len < SUB_LINE_MAX - 1u) {
            s->line[s->line_len++] = c;                     /* longer lines are cut / 过长的行被截断 */
        }
    }
    s->pos += (uint32_t)got;
    return 1;
}

/* index of the last cue starting at or before ms, or -1 (binary search) */
/* 起始时间不晚于 ms 的最后一条字幕的下标，没有则为 -1（二分查找） */
static int32_t last_at_or_before(const sub_t *s, uint32_t ms)
{
    uint32_t lo = 0, hi = s->n;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2u;
        if (cue_start(s, mid) <= ms) lo = mid + 1u; else hi = mid;
    }
    return (int32_t)lo - 1;
}

int sub_cue_at(const sub_t *s, uint32_t ms, uint32_t *a, uint32_t *b)
{
    int32_t i = last_at_or_before(s, ms + 300u);            /* a line about to start counts / 即将开始的行也算 */
    if (i < 0 || ms >= cue_end(s, (uint32_t)i)) return 0;
    *a = cue_start(s, (uint32_t)i);
    *b = cue_end(s, (uint32_t)i);
    return 1;
}

int sub_next_cue(const sub_t *s, uint32_t ms, uint32_t *a, uint32_t *b)
{
    uint32_t i = (uint32_t)(last_at_or_before(s, ms) + 1);
    if (i >= s->n) return 0;
    *a = cue_start(s, i);
    *b = cue_end(s, i);
    return 1;
}

int sub_prev_cue(const sub_t *s, uint32_t ms, uint32_t *a, uint32_t *b)
{
    if (!ms) return 0;
    int32_t i = last_at_or_before(s, ms - 1u);
    if (i < 0) return 0;
    *a = cue_start(s, (uint32_t)i);
    *b = cue_end(s, (uint32_t)i);
    return 1;
}

/* ---------------------------------------------------- display text --
 * Latin-1 letters U+00C0..U+00FF without their accents, in code point order.
 * ---- 显示文本 ----
 * 去掉重音符号后的 Latin-1 字母 U+00C0..U+00FF，按码位顺序排列。 */
static const char k_latin1[] = "AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiii" "dnooooo/ouuuuyty";

static int utf8_cont(char b) { return ((uint8_t)b & 0xC0u) == 0x80u; }   /* 10xxxxxx */

/* One byte of a file that is *not* valid UTF-8 at this point: old subtitle
 * files are often saved as Latin-1 / Windows-1252 (one byte per letter).
 * 文件中此处*不是*有效 UTF-8 的一个字节：旧字幕文件常以 Latin-1 /
 * Windows-1252 保存（每个字母一个字节）。 */
static char cp1252_fold(uint8_t c)
{
    if (c >= 0xC0u) return k_latin1[c - 0xC0u];
    switch (c) {
    case 0xA0u: return ' ';
    case 0x91u: case 0x92u: return '\'';                   /* curly single quotes / 弯单引号 */
    case 0x93u: case 0x94u: case 0xABu: case 0xBBu: return '"';
    case 0x96u: case 0x97u: return '-';                     /* en / em dash / 短破折号 / 长破折号 */
    case 0x85u: return '.';                                 /* ellipsis / 省略号 */
    case 0xA1u: return '!';
    case 0xBFu: return '?';
    default:    return '?';
    }
}

/* Time tags found while folding: <00:12.40> (enhanced LRC) or
 * <00:00:12.400> (WebVTT), with the output position of the text after it.
 * 折叠（fold）过程中发现的时间标签：<00:12.40>（增强型 LRC）或
 * <00:00:12.400>（WebVTT），以及其后文本在输出中的位置。 */
typedef struct { uint32_t ms[SUB_MAX_WORDS]; uint8_t pos[SUB_MAX_WORDS]; uint32_t n; } tags_t;

static uint32_t fold_core(const char *in, uint32_t n, char *out, uint32_t cap, tags_t *tg)
{
    uint32_t o = 0, tag_at = 0;
    int tag = 0;                                            /* inside <...> or {...} / 位于 <...> 或 {...} 内 */
    for (uint32_t i = 0; i < n && o + 1u < cap; ) {
        uint8_t c = (uint8_t)in[i];
        char add = 0;
        uint32_t used = 1;
        if (tag) {
            if (c == '>' || c == '}') {
                tag = 0;
                /* a whole <...> that is just a time stamp = word time tag;
                 * the '>' stops sub_parse_time, so it never reads past it
                 * 整个 <...> 只是一个时间戳 = 单词时间标签；
                 * '>' 会让 sub_parse_time 停下，因此它绝不会读过界 */
                uint32_t ms;
                const char *e;
                if (tg && c == '>' && tg->n < SUB_MAX_WORDS && in[tag_at] == '<' &&
                    sub_parse_time(in + tag_at + 1u, &e, &ms) && e == in + i) {
                    tg->ms[tg->n] = ms;
                    tg->pos[tg->n++] = (uint8_t)(o < 255u ? o : 255u);
                }
            }
            i++;
            continue;
        }
        if (c == '<' || c == '{') { tag = 1; tag_at = i; i++; continue; }   /* <i>, <b>, {\an8}, <00:01.20> */
        if (c < 0x80u) {
            add = (c < 0x20u) ? ' ' : (char)c;              /* line breaks become spaces / 换行变为空格 */
        } else if ((c & 0xE0u) == 0xC0u && i + 1u < n && utf8_cont(in[i + 1u])) {   /* 2-byte UTF-8 / 2 字节 UTF-8 */
            uint32_t cp = ((c & 0x1Fu) << 6) | ((uint8_t)in[i + 1u] & 0x3Fu);
            used = 2;
            if (cp >= 0xC0u && cp <= 0xFFu) add = k_latin1[cp - 0xC0u];
            else if (cp == 0xA0u) add = ' ';
            else if (cp == 0xABu || cp == 0xBBu) add = '"';
            else if (cp == 0xA1u) add = '!';
            else if (cp == 0xBFu) add = '?';
            else add = '?';
        } else if ((c & 0xF0u) == 0xE0u && i + 2u < n && utf8_cont(in[i + 1u]) && utf8_cont(in[i + 2u])) {   /* 3-byte UTF-8 / 3 字节 UTF-8 */
            used = 3;
            if (c == 0xE2u && (uint8_t)in[i + 1u] == 0x80u) {
                uint8_t d = (uint8_t)in[i + 2u];
                add = (d == 0x98u || d == 0x99u) ? '\'' : (d == 0x9Cu || d == 0x9Du) ? '"' :
                      (d == 0x93u || d == 0x94u) ? '-' : (d == 0xA6u) ? '.' : '?';
            } else add = '?';                               /* CJK etc.: no glyphs in 5x7 / CJK 等：5x7 字库中没有字形 */
        } else if ((c & 0xF8u) == 0xF0u && i + 3u < n && utf8_cont(in[i + 1u]) && utf8_cont(in[i + 2u]) && utf8_cont(in[i + 3u])) {
            used = 4; add = '?';                            /* emoji and other 4-byte / emoji 及其他 4 字节字符 */
        } else {
            add = cp1252_fold(c);                           /* not UTF-8: one Latin-1 byte / 非 UTF-8：一个 Latin-1 字节 */
        }
        i += used;
        if (add == ' ' && (o == 0 || out[o - 1u] == ' ')) continue;   /* collapse spaces / 合并连续空格 */
        if (add) out[o++] = add;
    }
    while (o && out[o - 1u] == ' ') o--;
    out[o] = 0;
    return o;
}

uint32_t sub_fold_ascii(const char *in, uint32_t n, char *out, uint32_t cap)
{
    return fold_core(in, n, out, cap, 0);
}

/* Raw text of cue i into s->chunk; returns its length. The chunk buffer is
 * free here: sub_process() always consumes a whole chunk before it returns.
 * The text ends at a blank line (SRT/VTT, several lines allowed) or at the
 * end of the line (LRC).
 * 把第 i 条字幕的原始文本读入 s->chunk；返回其长度。此时 chunk 缓冲区是空闲的：
 * sub_process() 总是在返回前处理完整个 chunk。文本在空行处结束（SRT/VTT，
 * 允许多行），或在行尾结束（LRC）。 */
static uint32_t read_cue_raw(sub_t *s, uint32_t i)
{
    afile_seek(&s->f, cue_off(s, i));
    int32_t got = afile_read(&s->f, s->chunk, SUB_CHUNK);
    afile_seek(&s->f, s->pos);                              /* indexing continues here / 索引从这里继续 */
    if (got < 0) got = 0;
    uint32_t len = 0;
    const char *c = (const char *)s->chunk;
    for (; len < (uint32_t)got; len++) {
        if (c[len] != '\n') continue;
        if (s->fmt == SUB_LRC) break;
        uint32_t k = len + 1u;
        if (k < (uint32_t)got && c[k] == '\r') k++;
        if (k >= (uint32_t)got || c[k] == '\n') break;      /* blank line / 空行 */
    }
    return len;
}

const char *sub_text_at(sub_t *s, uint32_t ms)
{
    if (s->fmt == SUB_NONE) return 0;
    int32_t i = last_at_or_before(s, ms);
    if (i < 0 || ms >= cue_end(s, (uint32_t)i)) return 0;
    if (i == s->shown) return s->text;
    uint32_t len = read_cue_raw(s, (uint32_t)i);
    sub_fold_ascii((const char *)s->chunk, len, s->text, sizeof s->text);
    s->shown = i;
    return s->text;
}

/* ------------------------------------------------------------ words --
 * Duration weight of a word for the estimate: its letters and digits, +2
 * for the short gap to the next word, more after punctuation where
 * speakers pause. Crude but language-neutral (no dictionary on the chip).
 * ---- 单词 ----
 * 用于估计的单词时长权重：其字母和数字的个数，加 2 表示到下一个单词的短暂
 * 间隔，标点后说话人会停顿，因此再多加一些。方法粗糙但与语言无关（芯片上
 * 没有词典）。 */
static uint32_t word_weight(const char *w, uint32_t len)
{
    uint32_t letters = 0;
    for (uint32_t k = 0; k < len; k++) {
        char c = w[k];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) letters++;
    }
    uint32_t wt = (letters ? letters : 1u) + 2u;
    char last = w[len - 1u];
    if (last == ',' || last == ';' || last == ':') wt += 3u;
    else if (last == '.' || last == '!' || last == '?') wt += 5u;
    return wt;
}

static int has_alnum(const char *w, uint32_t len)
{
    for (uint32_t k = 0; k < len; k++) {
        char c = w[k];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return 1;
    }
    return 0;
}

#define T_UNKNOWN 0xFFFFFFFFu

uint32_t sub_words_parse(const char *raw, uint32_t n, int32_t offset_ms,
                         uint32_t span_start, uint32_t span_end, sub_words_t *out)
{
    tags_t tg;
    tg.n = 0;
    uint32_t tl = fold_core(raw, n, out->text, sizeof out->text, &tg);
    out->n = 0;
    out->n_exact = 0;
    if (span_end < span_start) span_end = span_start;

    /* 1. split at spaces; tokens without letters or digits ("-", "...")
     *    are shown but are not words. Past SUB_MAX_WORDS, the last word
     *    absorbs the rest of the line.
     * 1. 按空格切分；不含字母或数字的记号（"-"、"..."）会显示，但不算单词。
     *    超过 SUB_MAX_WORDS 后，最后一个单词吞并该行的其余部分。 */
    for (uint32_t p = 0; p < tl; ) {
        while (p < tl && out->text[p] == ' ') p++;
        uint32_t q = p;
        while (q < tl && out->text[q] != ' ') q++;
        if (q > p && has_alnum(out->text + p, q - p)) {
            if (out->n < SUB_MAX_WORDS) {
                sub_word_t *w = &out->w[out->n++];
                w->off = (uint8_t)p;
                w->len = (uint8_t)(q - p);
                w->exact = 0;
                w->pad = 0;
                w->start_ms = T_UNKNOWN;
            } else {
                out->w[SUB_MAX_WORDS - 1u].len = (uint8_t)(q - out->w[SUB_MAX_WORDS - 1u].off);
            }
        }
        p = q;
    }
    if (!out->n) return 0;

    /* 2. tag times: a tag belongs to the first word starting at or after it */
    /* 2. 标签时间：一个标签属于在它处或其后开始的第一个单词 */
    for (uint32_t t = 0; t < tg.n; t++) {
        for (uint32_t k = 0; k < out->n; k++) {
            if (out->w[k].off < tg.pos[t]) continue;
            if (!out->w[k].exact) {
                int32_t ms = (int32_t)tg.ms[t] - offset_ms;
                out->w[k].start_ms = ms > 0 ? (uint32_t)ms : 0u;
                out->w[k].exact = 1;
                out->n_exact++;
            }
            break;
        }
    }
    /* tags out of order (bad file): keep the times rising */
    /* 标签乱序（文件有误）：保持时间递增 */
    for (uint32_t k = 1; k < out->n; k++)
        if (out->w[k].exact && out->w[k - 1u].exact && out->w[k].start_ms < out->w[k - 1u].start_ms)
            out->w[k].start_ms = out->w[k - 1u].start_ms;

    /* 3. estimate the rest: each run of untimed words shares the time from
     *    the known start before it (or span_start) to the next known start
     *    (or span_end) with the timed word just before it, by weight.
     * 3. 估计其余单词：每一串未定时的单词，与紧挨在它前面的已定时单词一起，
     *    按权重分摊从前面已知起点（或 span_start）到下一个已知起点
     *    （或 span_end）之间的时间。 */
    for (uint32_t k = 0; k < out->n; ) {
        if (out->w[k].exact) { k++; continue; }
        uint32_t i = k, j = k;
        while (j < out->n && !out->w[j].exact) j++;          /* run i .. j-1 / 一串 i .. j-1 */
        uint32_t first = i ? i - 1u : i;
        uint32_t L = i ? out->w[i - 1u].start_ms : span_start;
        uint32_t R = j < out->n ? out->w[j].start_ms : span_end;
        if (R < L) R = L;
        uint32_t W = 0, c = 0;
        for (uint32_t m = first; m < j; m++) W += word_weight(out->text + out->w[m].off, out->w[m].len);
        for (uint32_t m = first; m < j; m++) {
            if (m >= i) out->w[m].start_ms = L + (uint32_t)((uint64_t)(R - L) * c / W);
            c += word_weight(out->text + out->w[m].off, out->w[m].len);
        }
        k = j;
    }

    /* 4. a word ends where the next one starts; the last one at span_end */
    /* 4. 一个单词在下一个单词开始处结束；最后一个在 span_end 结束 */
    for (uint32_t k = 0; k < out->n; k++) {
        uint32_t e = k + 1u < out->n ? out->w[k + 1u].start_ms : span_end;
        if (e <= out->w[k].start_ms) e = out->w[k].start_ms + (k + 1u < out->n ? 0u : 300u);
        out->w[k].end_ms = e;
    }
    return out->n;
}

int sub_words(sub_t *s, uint32_t ms, uint32_t span_start, uint32_t span_end, sub_words_t *out)
{
    out->n = 0;
    if (s->fmt == SUB_NONE) return 0;
    int32_t i = last_at_or_before(s, ms);
    if (i < 0 || ms >= cue_end(s, (uint32_t)i)) return 0;
    uint32_t a = cue_start(s, (uint32_t)i), b = cue_end(s, (uint32_t)i);
    /* the speech span, clipped to the line */
    /* 语音区间，裁剪到该行范围内 */
    if (span_start < a) span_start = a;
    if (span_end > b || span_end <= span_start) span_end = b;
    out->cue_start_ms = a;
    out->cue_end_ms = b;
    uint32_t len = read_cue_raw(s, (uint32_t)i);
    return sub_words_parse((const char *)s->chunk, len, s->fmt == SUB_LRC ? s->lrc_offset_ms : 0,
                           span_start, span_end, out) > 0;
}

uint32_t sub_words_in_range(const sub_words_t *w, uint32_t a, uint32_t b, int *first, int *last)
{
    uint32_t cnt = 0, mid = a + (b - a) / 2u;
    *first = *last = -1;
    if (b <= a) return 0;
    for (uint32_t k = 0; k < w->n; k++) {
        uint32_t ws = w->w[k].start_ms, we = w->w[k].end_ms;
        uint32_t lo = ws > a ? ws : a, hi = we < b ? we : b;
        uint32_t ov = hi > lo ? hi - lo : 0u;
        /* ov > 0 first: a zero-length word must not match everything */
        /* 先判断 ov > 0：长度为 0 的单词不能匹配一切 */
        if ((ov && (ov * 2u >= we - ws || ov >= 100u)) || (mid >= ws && mid < we)) {
            if (*first < 0) *first = (int)k;
            *last = (int)k;
            cnt++;
        }
    }
    return cnt;
}
