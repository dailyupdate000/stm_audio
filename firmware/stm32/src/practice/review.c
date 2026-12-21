/*
 * review.c -- Leitner review list from stats.csv. See review.h for the idea.
 *
 * stats.csv columns (written by app/practice.c save_stats()):
 *   date,time,file,phrase_start_ms,phrase_len_ms,score,wrong_parts,
 *   speed_ratio_x100,playback_speed_x100[,pitch_score]
 * The path is not quoted and could contain commas, so the line is read from
 * both ends: date and time from the left, the numbers from the right, and
 * whatever is in between is the path. Older logs (before pitch_score) have
 * 6 numbers at the end, newer ones 7; both are understood.
 *
 * Place in the app: the last stage of the practice loop. compare.c scores an
 * attempt -> practice.c appends a line to stats.csv -> later, the Review
 * menu calls review_begin() + review_step() (once per main-loop pass) and
 * shows rv->due[]; picking one starts practice on that exact range.
 *
 * Design: nothing but the log is stored. The Leitner box of each phrase is
 * recomputed by replaying its attempts in file order, so it can never get
 * out of step with the facts. Memory: one review_t (~2.1 KB, CCM), which
 * includes the file object, a 128-byte read chunk and a 192-byte line buffer.
 *
 * Limit: lines longer than 191 characters are cut and then fail to parse
 * (their trailing numbers are lost), so they are skipped. practice.c keeps
 * the path in a 128-byte buffer, so its lines stay below ~185 characters;
 * only a hand-edited log can hit this.
 */
#include "review.h"
#include <string.h>
#include <stdlib.h>

/* Calendar date -> days since 2000-01-01, so "how many days ago" is a plain
 * subtraction across months and leap years. */
uint16_t review_day_number(uint32_t y, uint32_t m, uint32_t d)
{
    /* days_from_civil (H. Hinnant): proleptic Gregorian calendar, exact */
    /* The year is taken to start on 1 March, so the leap day is the LAST day
     * of the year: Jan/Feb belong to the previous year (y -= ...), and the
     * day of year is a simple formula of the shifted month (Mar = 0). */
    y -= m <= 2u;
    uint32_t era = y / 400u, yoe = y - era * 400u;
    uint32_t doy = (153u * (m + (m > 2u ? (uint32_t)-3 : 9u)) + 2u) / 5u + d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    /* 730425 = days from 0000-03-01 to 2000-01-01 (Hinnant's 719468 to
     * 1970-01-01, plus 10957 days 1970..2000). */
    int32_t days = (int32_t)(era * 146097u + doe) - 730425;   /* 0 = 2000-01-01 */
    return (uint16_t)(days < 0 ? 0 : days > 65535 ? 65535 : days);
}

/* Leitner interval: box b is due again 2^(b-1) days after its last attempt;
 * box 0 is due at once. */
uint32_t review_interval_days(uint8_t box)
{
    return box == 0u ? 0u : 1u << (box - 1u);              /* 0, 1, 2, 4, 8, 16, 32, 64 */
}

/* 32-bit FNV-1a hash of the path: identifies a file in 4 bytes instead of
 * storing the whole path per phrase. (A collision would merge two files'
 * phrases only if they also had the same start_ms: negligible.) */
static uint32_t fnv1a(const char *s, uint32_t n)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) { h ^= (uint8_t)s[i]; h *= 16777619u; }
    return h;
}

/* 1 if [s, e) is non-empty and only digits. */
static int all_digits(const char *s, const char *e)
{
    if (s >= e) return 0;
    for (; s < e; s++) if (*s < '0' || *s > '9') return 0;
    return 1;
}

/* Split one log line. Returns 1 and the fields if it is a data line. */
/* The fields we need: path (points INTO the line buffer; 0-terminated where
 * the first numeric field begins), day number, phrase start and length in
 * ms, the word score and the number of wrong parts. Valid only while that
 * buffer is unchanged. */
typedef struct { const char *path; uint32_t path_len; uint16_t day; uint32_t start, len, score, wrong; } rec_t;

/* Modifies l in place (commas become '\0' while splitting). */
static int parse_line(char *l, rec_t *r)
{
    char *f[24];
    uint32_t nf = 0;
    f[nf++] = l;
    for (char *p = l; *p && nf < 24u; p++) if (*p == ',') { *p = 0; f[nf++] = p + 1; }
    /* A data line starts with "YYYY-MM-DD"; the header ("date,...") and
     * anything else is rejected here. */
    if (nf < 9u || strlen(f[0]) != 10u || f[0][4] != '-') return 0;   /* header or junk */

    /* Count all-digit fields from the right, at most 7 (new format), and
     * always leave date, time and at least one path field. A path field
     * such as "unit3.mp3" is not all digits, so the count stops there. */
    uint32_t nnum = 0;                                     /* numeric fields at the end */
    while (nnum < 7u && nnum + 3u < nf && all_digits(f[nf - 1u - nnum], f[nf - 1u - nnum] + strlen(f[nf - 1u - nnum])))
        nnum++;
    if (nnum < 6u) return 0;
    uint32_t first_num = nf - nnum;                        /* phrase_start_ms */
    r->path = f[2];
    /* the path is f[2] .. f[first_num-1]; put the commas back */
    for (uint32_t k = 3; k < first_num; k++) f[k][-1] = ',';
    r->path_len = (uint32_t)strlen(f[2]);
    /* "YYYY-MM-DD": atoi stops at each '-', so the three numbers are read
     * from offsets 0, 5 and 8. */
    r->day = review_day_number((uint32_t)atoi(f[0]), (uint32_t)atoi(f[0] + 5), (uint32_t)atoi(f[0] + 8));
    r->start = (uint32_t)strtoul(f[first_num], 0, 10);
    r->len = (uint32_t)strtoul(f[first_num + 1u], 0, 10);
    r->score = (uint32_t)strtoul(f[first_num + 2u], 0, 10);
    r->wrong = (uint32_t)strtoul(f[first_num + 3u], 0, 10);   /* wrong_parts (n_seg) */
    return 1;
}

/* "How well known" -- used to choose which phrase to forget when the table
 * is full: a high box with a high score is the safest to drop. */
static uint32_t knownness(const review_item_t *it) { return (uint32_t)it->box * 100u + it->last_score; }

/*
 * Apply one logged attempt. A phrase is identified by (hash of path,
 * start_ms). New phrase: take a free slot, or evict the best-known one.
 * PITFALL: an evicted phrase's history is gone; if it appears again later in
 * the log, it restarts from box 0 with only the later attempts.
 */
static void add_record(review_t *rv, const rec_t *r, uint32_t line_off)
{
    uint32_t key = fnv1a(r->path, r->path_len);
    review_item_t *it = 0;
    for (uint32_t i = 0; i < rv->n; i++)
        if (rv->item[i].key == key && rv->item[i].start_ms == r->start) { it = &rv->item[i]; break; }
    if (!it) {
        if (rv->n < REVIEW_TABLE) it = &rv->item[rv->n++];
        else {
            it = &rv->item[0];
            for (uint32_t i = 1; i < rv->n; i++) if (knownness(&rv->item[i]) > knownness(it)) it = &rv->item[i];
        }
        memset(it, 0, sizeof *it);
        it->key = key;
        it->start_ms = r->start;
        /* Display name: the part after the last '/', cut to 15 characters
         * (the memset above provides the terminating 0). */
        const char *base = r->path, *slash = strrchr(r->path, '/');
        if (slash && slash + 1 < r->path + r->path_len) base = slash + 1;
        strncpy(it->name, base, sizeof it->name - 1u);
    }
    /* the Leitner rule */
    /* Pass = score >= pass_score AND no wrong parts: the same rule as
     * app/practice.c (success vibration, auto-next), so an attempt the device
     * called a fail never moves a phrase up a box. Pass: one box up, at most
     * REVIEW_MAX_BOX (7, a 64-day interval). Fail: back to box 0, due today. */
    uint8_t score = (uint8_t)(r->score > 100u ? 100u : r->score);
    if (score >= rv->pass_score && r->wrong == 0u) { if (it->box < REVIEW_MAX_BOX) it->box++; }
    else it->box = 0;
    it->last_score = score;
    if (score > it->best_score) it->best_score = score;
    if (it->attempts < 255u) it->attempts++;
    it->last_day = r->day;
    it->len_ms = (uint16_t)(r->len > 65535u ? 65535u : r->len);
    it->line_off = line_off;                               /* newest line wins */
}

/* Is item y more urgent than item x? Lowest box, then lowest score, then
 * the one practised longest ago. */
static int more_urgent(const review_item_t *y, const review_item_t *x)
{
    if (y->box != x->box) return y->box < x->box;
    if (y->last_score != x->last_score) return y->last_score < x->last_score;
    return y->last_day < x->last_day;
}

/* Due rule: today - last_day >= review_interval_days(box). Fills rv->due[]
 * (indexes into rv->item[]) with up to REVIEW_MAX items, most urgent first.
 * HINT: if the list looks wrong, check the RTC date first (today), then
 * pass_score: a high pass score keeps phrases in box 0 (due every day).
 * To test the intervals, pass a later `today` to review_begin() on the PC. */
static void build_due_list(review_t *rv)
{
    /* Collect every due phrase first (the table has at most REVIEW_TABLE),
     * sort them, and only then keep the REVIEW_MAX most urgent ones. Cutting
     * before sorting would drop urgent phrases that sit late in the table. */
    uint8_t all[REVIEW_TABLE];
    uint32_t n = 0;
    for (uint32_t i = 0; i < rv->n; i++) {
        const review_item_t *it = &rv->item[i];
        /* a clock that is behind the log (not set yet) counts as age 0 */
        uint32_t age = rv->today >= it->last_day ? (uint32_t)(rv->today - it->last_day) : 0u;
        if (age >= review_interval_days(it->box)) all[n++] = (uint8_t)i;
    }
    for (uint32_t a = 1; a < n; a++)                        /* insertion sort, n <= 32 */
        for (uint32_t k = a; k > 0 && more_urgent(&rv->item[all[k]], &rv->item[all[k - 1u]]); k--) {
            uint8_t t = all[k]; all[k] = all[k - 1u]; all[k - 1u] = t;
        }
    rv->n_due = n < REVIEW_MAX ? n : REVIEW_MAX;
    memcpy(rv->due, all, rv->n_due);
}

/* Start a scan. today: review_day_number() of the RTC date; pass_score: the
 * setting (default 80). If the log cannot be opened, the scan is "done" at
 * once with an empty list and -1 is returned. */
int review_begin(review_t *rv, const char *stats_path, uint16_t today, uint8_t pass_score)
{
    memset(rv, 0, sizeof *rv);
    rv->today = today;
    rv->pass_score = pass_score;
    if (afile_open(&rv->f, stats_path, AFILE_READ) != 0) { rv->done = 1; return -1; }
    rv->busy = 1;
    return 0;
}

/*
 * Read up to 4 x 128 bytes, split them into lines, and apply each complete
 * line. Bounded work per call, so the audio never starves while a long log
 * is read. At end of file: close, build the due list, return 0.
 * rv->pos is the file offset of the current chunk, so rv->line_off (file
 * offset where the current line starts) can be stored per phrase and used
 * later by review_item_path(). A last line without '\n' is not applied.
 */
int review_step(review_t *rv)
{
    if (!rv->busy) return 0;
    for (int rep = 0; rep < 4; rep++) {                    /* ~512 bytes per call */
        int32_t got = afile_read(&rv->f, rv->chunk, sizeof rv->chunk);
        if (got <= 0) {
            afile_close(&rv->f);
            rv->busy = 0;
            rv->done = 1;
            build_due_list(rv);
            return 0;
        }
        for (int32_t i = 0; i < got; i++) {
            char c = (char)rv->chunk[i];
            if (c == '\n') {
                rec_t r;
                rv->line[rv->line_len] = 0;
                /* accept CRLF logs (edited on a PC) */
                if (rv->line_len && rv->line[rv->line_len - 1u] == '\r') rv->line[rv->line_len - 1u] = 0;
                if (parse_line(rv->line, &r)) add_record(rv, &r, rv->line_off);
                rv->line_len = 0;
                rv->line_off = rv->pos + (uint32_t)i + 1u;
            } else if (rv->line_len < sizeof rv->line - 1u) {
                rv->line[rv->line_len++] = c;              /* excess characters are dropped */
            }
        }
        rv->pos += (uint32_t)got;
    }
    return 1;
}

/* The table keeps only a 16-char name, so the full path of a chosen item is
 * read back from its newest log line (it->line_off). Returns 0 and the path
 * in out[cap], or -1 (file gone, line unparsable, or path too long). */
int review_item_path(const char *stats_path, const review_item_t *it, char *out, uint32_t cap)
{
    afile_t f;
    char line[192];
    if (afile_open(&f, stats_path, AFILE_READ) != 0) return -1;
    afile_seek(&f, it->line_off);
    int32_t got = afile_read(&f, line, sizeof line - 1u);
    afile_close(&f);
    if (got <= 0) return -1;
    line[got] = 0;
    char *nl = strchr(line, '\n');
    if (nl) *nl = 0;
    if (nl && nl > line && nl[-1] == '\r') nl[-1] = 0;
    rec_t r;
    if (!parse_line(line, &r) || r.path_len + 1u > cap) return -1;
    memcpy(out, r.path, r.path_len);
    out[r.path_len] = 0;
    return 0;
}
