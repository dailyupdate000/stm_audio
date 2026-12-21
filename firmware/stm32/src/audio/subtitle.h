/*
 * subtitle.h -- subtitles / transcripts shown while the audio plays, and
 * used as exact phrase boundaries for practice.
 *
 * Put a text file with the SAME NAME as the audio next to it:
 *
 *     /English/lesson01.mp3
 *     /English/lesson01.srt     (or .vtt or .lrc)
 *
 * Supported formats (all common, all plain text, UTF-8 or ASCII):
 *
 *   SRT  (SubRip, most video/podcast subtitle tools)
 *        1
 *        00:00:01,200 --> 00:00:03,900
 *        Where is the station?
 *
 *   VTT  (WebVTT, YouTube / browsers): like SRT, "WEBVTT" header, '.' before
 *        the milliseconds, hours optional (01:02.500).
 *
 *   LRC  (song lyrics / language-course transcripts)
 *        [00:01.20]Where is the station?
 *        [00:03.90]It's next to the bank.
 *        A line ends where the next one starts. Several time tags on one line
 *        and the [offset:+/-ms] tag are supported.
 *
 * How it works (pictures: docs/images/subtitle_index.svg, docs/algorithms.md 6):
 *
 *   1. INDEX. The file is read in small pieces from the main loop
 *      (sub_process(), ~512 bytes per call, so audio never starves). For
 *      every cue only 8 bytes are kept: start, duration (10 ms units) and the
 *      FILE OFFSET of its text. 512 cues = 4 KB of RAM, whatever the length
 *      of the texts.
 *   2. LOOK UP. Cues are sorted by start time, so the cue at the playback
 *      position is found by binary search (9 steps for 512 cues).
 *   3. SHOW. Only when the current cue changes, its text is read from the
 *      file (one small read at the stored offset), cleaned (HTML/ASS tags
 *      removed, lines joined) and folded to ASCII for the 5x7 font: accented
 *      Latin letters lose their accent (e -> e), typographic quotes/dashes
 *      become plain ones, other scripts show as '?'.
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
 *
 * Hardware-free (uses afile.h): the same code runs in tests/host.
 */
#ifndef SUBTITLE_H
#define SUBTITLE_H

#include "platform.h"
#include "afile.h"

#define SUB_MAX_CUES     512u            /* ~25 min at one line every 3 s       */
#define SUB_TEXT_MAX     120u            /* characters kept for the display     */
#define SUB_LINE_MAX     160u            /* longest line handled while indexing */
#define SUB_CHUNK        256u            /* bytes read per indexing step        */
#define SUB_LRC_MAX_MS   10000u          /* an LRC line is shown at most 10 s   */

typedef enum { SUB_NONE = 0, SUB_SRT, SUB_VTT, SUB_LRC } sub_format_t;

typedef struct sub_s {
    afile_t      f;
    sub_format_t fmt;
    /* index: two 32-bit words per cue, see subtitle.c pack() */
    uint32_t     cue[SUB_MAX_CUES][2];
    uint32_t     n;
    uint32_t     overflow;               /* cues dropped because the index was full */
    /* incremental parser */
    uint32_t     pos;                    /* next byte to read                   */
    int          done;                   /* whole file indexed                  */
    char         line[SUB_LINE_MAX];
    uint32_t     line_len, line_off;     /* current line and its file offset    */
    int          srt_state;              /* 0 wait timing, 1 wait text, 2 in text */
    uint32_t     srt_a, srt_b;           /* timing of the cue being parsed (ms) */
    int32_t      lrc_offset_ms;          /* [offset:] tag                       */
    uint8_t      chunk[SUB_CHUNK];
    /* display cache */
    int32_t      shown;                  /* cue index whose text is in text[], -1 none */
    char         text[SUB_TEXT_MAX + 1];
} sub_t;

/* Look for <audio name>.srt / .vtt / .lrc. Returns 0 if one was opened. */
int          sub_open(sub_t *s, const char *audio_path);
void         sub_close(sub_t *s);
int          sub_active(const sub_t *s);          /* a file is open             */
/* Index the next piece of the file; cheap, call from the main loop.
 * Returns 1 while there is more to do. */
int          sub_process(sub_t *s);
uint32_t     sub_count(const sub_t *s);

/* Text of the cue showing at ms (ASCII, may be ""), or NULL between cues. */
const char  *sub_text_at(sub_t *s, uint32_t ms);
/* Cue containing ms (or starting within 300 ms after it): 1 + times. */
int          sub_cue_at(const sub_t *s, uint32_t ms, uint32_t *start, uint32_t *end);
/* First cue starting after ms / last cue starting before ms. */
int          sub_next_cue(const sub_t *s, uint32_t ms, uint32_t *start, uint32_t *end);
int          sub_prev_cue(const sub_t *s, uint32_t ms, uint32_t *start, uint32_t *end);

/* ---- words of a line, with times (practice: "which word was wrong") ---- */
#define SUB_MAX_WORDS    24u             /* more words: the rest share the last */

typedef struct {
    uint8_t  off, len;                   /* the word in sub_words_t.text         */
    uint8_t  exact;                      /* 1: time from a tag, 0: estimated     */
    uint8_t  pad;
    uint32_t start_ms, end_ms;           /* file time; end = next word's start   */
} sub_word_t;

typedef struct {
    char       text[SUB_TEXT_MAX + 1];   /* the line as shown (ASCII, tags removed) */
    uint8_t    n;                        /* words                                */
    uint8_t    n_exact;                  /* words with their own time tag        */
    uint32_t   cue_start_ms, cue_end_ms; /* the subtitle line                    */
    sub_word_t w[SUB_MAX_WORDS];
} sub_words_t;

/* Words of the line showing at ms. Words without a time tag are spread over
 * span_start..span_end (the part where the speaker really talks; pass the
 * cue times if unknown), clipped to the line. Returns 1 if a line was found
 * and it has at least one word. Reads the file (one small read). */
int          sub_words(sub_t *s, uint32_t ms, uint32_t span_start, uint32_t span_end, sub_words_t *out);
/* Words whose time overlaps a..b (file ms), by the rule used for marking
 * wrong words: the overlap is at least half the word or 100 ms, or the word
 * contains the middle of a..b. Returns how many; first and last get their range. */
uint32_t     sub_words_in_range(const sub_words_t *w, uint32_t a, uint32_t b, int *first, int *last);

/* Helpers, public for the tests. */
int          sub_parse_time(const char *p, const char **end, uint32_t *ms);
uint32_t     sub_fold_ascii(const char *in, uint32_t n, char *out, uint32_t cap);
/* sub_words() without the file: raw = the line as stored in the file (tags
 * included), offset_ms is subtracted from tag times (LRC [offset:]). */
uint32_t     sub_words_parse(const char *raw, uint32_t n, int32_t offset_ms,
                             uint32_t span_start, uint32_t span_end, sub_words_t *out);

#endif
