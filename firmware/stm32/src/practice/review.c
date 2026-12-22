/*
 * review.c -- Leitner review list from stats.csv. See review.h for the idea.
 * review.c —— 根据 stats.csv 生成的复习（莱特纳盒）列表。思路见 review.h。
 *
 * stats.csv columns (written by app/practice.c save_stats()):
 *   date,time,file,phrase_start_ms,phrase_len_ms,score,wrong_parts,
 *   speed_ratio_x100,playback_speed_x100[,pitch_score]
 * The path is not quoted and could contain commas, so the line is read from
 * both ends: date and time from the left, the numbers from the right, and
 * whatever is in between is the path. Older logs (before pitch_score) have
 * 6 numbers at the end, newer ones 7; both are understood.
 * stats.csv 的列（由 app/practice.c 的 save_stats() 写入）见上。路径没有加
 * 引号，可能包含逗号，因此从两端读取一行：日期和时间从左边读，数字从右边读，
 * 中间剩下的就是路径。旧日志（引入 pitch_score 之前）末尾有 6 个数字，新日志
 * 有 7 个；两种都能识别。
 *
 * Place in the app: the last stage of the practice loop. compare.c scores an
 * attempt -> practice.c appends a line to stats.csv -> later, the Review
 * menu calls review_begin() + review_step() (once per main-loop pass) and
 * shows rv->due[]; picking one starts practice on that exact range.
 * 在应用中的位置：练习循环的最后一个阶段。compare.c 为一次尝试打分 ->
 * practice.c 向 stats.csv 追加一行 -> 之后 Review 菜单调用 review_begin() +
 * review_step()（主循环每轮一次）并显示 rv->due[]；选中一项就在该精确区间上
 * 开始练习。
 *
 * Design: nothing but the log is stored. The Leitner box of each phrase is
 * recomputed by replaying its attempts in file order, so it can never get
 * out of step with the facts. Memory: one review_t (~2.1 KB, CCM), which
 * includes the file object, a 128-byte read chunk and a 192-byte line buffer.
 * 设计：除日志外不存储任何东西。每个短语的莱特纳盒是按文件顺序重放其所有尝试
 * 重新计算出来的，因此永远不会与事实脱节。内存：一个 review_t（约 2.1 KB，
 * CCM），其中包括文件对象、128 字节的读取块和 192 字节的行缓冲区。
 *
 * Limit: lines longer than 191 characters are cut and then fail to parse
 * (their trailing numbers are lost), so they are skipped. practice.c keeps
 * the path in a 128-byte buffer, so its lines stay below ~185 characters;
 * only a hand-edited log can hit this.
 * 限制：超过 191 个字符的行会被截断，进而解析失败（末尾的数字丢失），因此被
 * 跳过。practice.c 把路径保存在 128 字节的缓冲区中，所以它写的行都在约 185 个
 * 字符以内；只有手工编辑过的日志才会触及这个限制。
 */
#include "review.h"
#include <string.h>
#include <stdlib.h>

/* Calendar date -> days since 2000-01-01, so "how many days ago" is a plain
 * subtraction across months and leap years.
 * 日历日期 -> 自 2000-01-01 起的天数，这样"多少天前"在跨月和闰年时也只是一次
 * 简单的减法。 */
uint16_t review_day_number(uint32_t y, uint32_t m, uint32_t d)
{
    /* days_from_civil (H. Hinnant): proleptic Gregorian calendar, exact
     * days_from_civil（H. Hinnant）：外推格里高利历，结果精确 */
    /* The year is taken to start on 1 March, so the leap day is the LAST day
     * of the year: Jan/Feb belong to the previous year (y -= ...), and the
     * day of year is a simple formula of the shifted month (Mar = 0).
     * 把一年视为从 3 月 1 日开始，这样闰日就是一年的最后一天：1 月/2 月归入
     * 上一年（y -= ...），一年中的第几天就是平移后月份（3 月 = 0）的简单公式。 */
    y -= m <= 2u;
    uint32_t era = y / 400u, yoe = y - era * 400u;
    uint32_t doy = (153u * (m + (m > 2u ? (uint32_t)-3 : 9u)) + 2u) / 5u + d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    /* 730425 = days from 0000-03-01 to 2000-01-01 (Hinnant's 719468 to
     * 1970-01-01, plus 10957 days 1970..2000).
     * 730425 = 从 0000-03-01 到 2000-01-01 的天数（Hinnant 的 719468 是到
     * 1970-01-01 的天数，再加上 1970..2000 的 10957 天）。 */
    int32_t days = (int32_t)(era * 146097u + doe) - 730425;   /* 0 = 2000-01-01 */
    return (uint16_t)(days < 0 ? 0 : days > 65535 ? 65535 : days);
}

/* Leitner interval: box b is due again 2^(b-1) days after its last attempt;
 * box 0 is due at once.
 * 莱特纳间隔：第 b 盒在最后一次尝试后 2^(b-1) 天再次到期；第 0 盒立即到期。 */
uint32_t review_interval_days(uint8_t box)
{
    return box == 0u ? 0u : 1u << (box - 1u);              /* 0, 1, 2, 4, 8, 16, 32, 64 */
}

/* 32-bit FNV-1a hash of the path: identifies a file in 4 bytes instead of
 * storing the whole path per phrase. (A collision would merge two files'
 * phrases only if they also had the same start_ms: negligible.)
 * 路径的 32 位 FNV-1a 哈希：用 4 字节标识一个文件，而不是为每个短语保存整个
 * 路径。（只有在两个文件的短语还具有相同 start_ms 时，哈希冲突才会把它们合并：
 * 可以忽略。） */
static uint32_t fnv1a(const char *s, uint32_t n)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) { h ^= (uint8_t)s[i]; h *= 16777619u; }
    return h;
}

/* 1 if [s, e) is non-empty and only digits.
 * 若 [s, e) 非空且全为数字则返回 1。 */
static int all_digits(const char *s, const char *e)
{
    if (s >= e) return 0;
    for (; s < e; s++) if (*s < '0' || *s > '9') return 0;
    return 1;
}

/* Split one log line. Returns 1 and the fields if it is a data line.
 * 拆分一行日志。若为数据行，返回 1 并给出各字段。 */
/* The fields we need: path (points INTO the line buffer; 0-terminated where
 * the first numeric field begins), day number, phrase start and length in
 * ms, the word score and the number of wrong parts. Valid only while that
 * buffer is unchanged.
 * 我们需要的字段：路径（指向行缓冲区内部；在第一个数字字段开始处以 0 结尾）、
 * 天数编号、短语起点和长度（ms）、词语得分以及错误部分的数量。仅在该缓冲区
 * 未被改动时有效。 */
typedef struct { const char *path; uint32_t path_len; uint16_t day; uint32_t start, len, score, wrong; } rec_t;

/* Modifies l in place (commas become '\0' while splitting).
 * 就地修改 l（拆分时逗号变为 '\0'）。 */
static int parse_line(char *l, rec_t *r)
{
    char *f[24];
    uint32_t nf = 0;
    f[nf++] = l;
    for (char *p = l; *p && nf < 24u; p++) if (*p == ',') { *p = 0; f[nf++] = p + 1; }
    /* A data line starts with "YYYY-MM-DD"; the header ("date,...") and
     * anything else is rejected here.
     * 数据行以 "YYYY-MM-DD" 开头；表头（"date,..."）及其他任何内容在这里
     * 被拒绝。 */
    if (nf < 9u || strlen(f[0]) != 10u || f[0][4] != '-') return 0;   /* header or junk / 表头或无效内容 */

    /* Count all-digit fields from the right, at most 7 (new format), and
     * always leave date, time and at least one path field. A path field
     * such as "unit3.mp3" is not all digits, so the count stops there.
     * 从右往左统计全数字字段，最多 7 个（新格式），并始终保留日期、时间和至少
     * 一个路径字段。像 "unit3.mp3" 这样的路径字段不全是数字，所以计数在那里
     * 停止。 */
    uint32_t nnum = 0;                                     /* numeric fields at the end / 末尾的数字字段数 */
    while (nnum < 7u && nnum + 3u < nf && all_digits(f[nf - 1u - nnum], f[nf - 1u - nnum] + strlen(f[nf - 1u - nnum])))
        nnum++;
    if (nnum < 6u) return 0;
    uint32_t first_num = nf - nnum;                        /* phrase_start_ms */
    r->path = f[2];
    /* the path is f[2] .. f[first_num-1]; put the commas back
     * 路径是 f[2] .. f[first_num-1]；把逗号放回去 */
    for (uint32_t k = 3; k < first_num; k++) f[k][-1] = ',';
    r->path_len = (uint32_t)strlen(f[2]);
    /* "YYYY-MM-DD": atoi stops at each '-', so the three numbers are read
     * from offsets 0, 5 and 8.
     * "YYYY-MM-DD"：atoi 遇到 '-' 就停止，因此三个数字分别从偏移 0、5、8
     * 读取。 */
    r->day = review_day_number((uint32_t)atoi(f[0]), (uint32_t)atoi(f[0] + 5), (uint32_t)atoi(f[0] + 8));
    r->start = (uint32_t)strtoul(f[first_num], 0, 10);
    r->len = (uint32_t)strtoul(f[first_num + 1u], 0, 10);
    r->score = (uint32_t)strtoul(f[first_num + 2u], 0, 10);
    r->wrong = (uint32_t)strtoul(f[first_num + 3u], 0, 10);   /* wrong_parts (n_seg) */
    return 1;
}

/* "How well known" -- used to choose which phrase to forget when the table
 * is full: a high box with a high score is the safest to drop.
 * "掌握程度" —— 表满时用来选择遗忘哪个短语：盒号高且得分高的最适合丢弃。 */
static uint32_t knownness(const review_item_t *it) { return (uint32_t)it->box * 100u + it->last_score; }

/*
 * Apply one logged attempt. A phrase is identified by (hash of path,
 * start_ms). New phrase: take a free slot, or evict the best-known one.
 * PITFALL: an evicted phrase's history is gone; if it appears again later in
 * the log, it restarts from box 0 with only the later attempts.
 * 应用一条记录下的尝试。短语由（路径哈希，start_ms）标识。新短语：占用一个
 * 空槽，或者淘汰掌握得最好的那个。
 * 陷阱：被淘汰短语的历史就此丢失；如果它之后又出现在日志中，会从第 0 盒重新
 * 开始，只计入之后的尝试。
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
         * (the memset above provides the terminating 0).
         * 显示名：最后一个 '/' 之后的部分，截取到 15 个字符（上面的 memset
         * 提供了结尾的 0）。 */
        const char *base = r->path, *slash = strrchr(r->path, '/');
        if (slash && slash + 1 < r->path + r->path_len) base = slash + 1;
        strncpy(it->name, base, sizeof it->name - 1u);
    }
    /* the Leitner rule
     * 莱特纳规则 */
    /* Pass = score >= pass_score AND no wrong parts: the same rule as
     * app/practice.c (success vibration, auto-next), so an attempt the device
     * called a fail never moves a phrase up a box. Pass: one box up, at most
     * REVIEW_MAX_BOX (7, a 64-day interval). Fail: back to box 0, due today.
     * 通过 = 得分 >= pass_score 并且没有错误部分：与 app/practice.c 的规则
     * 相同（成功振动、自动进入下一句），因此设备判为失败的尝试绝不会让短语升盒。
     * 通过：升一盒，最多到 REVIEW_MAX_BOX（7，间隔 64 天）。失败：回到第 0 盒，
     * 今天到期。 */
    uint8_t score = (uint8_t)(r->score > 100u ? 100u : r->score);
    if (score >= rv->pass_score && r->wrong == 0u) { if (it->box < REVIEW_MAX_BOX) it->box++; }
    else it->box = 0;
    it->last_score = score;
    if (score > it->best_score) it->best_score = score;
    if (it->attempts < 255u) it->attempts++;
    it->last_day = r->day;
    it->len_ms = (uint16_t)(r->len > 65535u ? 65535u : r->len);
    it->line_off = line_off;                               /* newest line wins / 以最新的一行为准 */
}

/* Is item y more urgent than item x? Lowest box, then lowest score, then
 * the one practised longest ago.
 * 条目 y 是否比条目 x 更紧急？先比盒号（低者优先），再比得分（低者优先），
 * 最后比上次练习时间（越久越优先）。 */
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
 * To test the intervals, pass a later `today` to review_begin() on the PC.
 * 到期规则：today - last_day >= review_interval_days(box)。用最多 REVIEW_MAX
 * 个条目（rv->item[] 的索引）填充 rv->due[]，最紧急的排在最前。
 * 提示：如果列表看起来不对，先检查 RTC 日期（today），再检查 pass_score：通过
 * 分数设得过高会让短语一直留在第 0 盒（每天到期）。要测试间隔，可在 PC 上给
 * review_begin() 传入一个更晚的 `today`。 */
static void build_due_list(review_t *rv)
{
    /* Collect every due phrase first (the table has at most REVIEW_TABLE),
     * sort them, and only then keep the REVIEW_MAX most urgent ones. Cutting
     * before sorting would drop urgent phrases that sit late in the table.
     * 先收集所有到期的短语（表中最多 REVIEW_TABLE 个），排序，然后才保留最
     * 紧急的 REVIEW_MAX 个。若在排序前截断，会丢掉位于表靠后位置的紧急短语。 */
    uint8_t all[REVIEW_TABLE];
    uint32_t n = 0;
    for (uint32_t i = 0; i < rv->n; i++) {
        const review_item_t *it = &rv->item[i];
        /* a clock that is behind the log (not set yet) counts as age 0
         * 时钟落后于日志（尚未设置）时，按间隔 0 天计算 */
        uint32_t age = rv->today >= it->last_day ? (uint32_t)(rv->today - it->last_day) : 0u;
        if (age >= review_interval_days(it->box)) all[n++] = (uint8_t)i;
    }
    for (uint32_t a = 1; a < n; a++)                        /* insertion sort, n <= 32 / 插入排序，n <= 32 */
        for (uint32_t k = a; k > 0 && more_urgent(&rv->item[all[k]], &rv->item[all[k - 1u]]); k--) {
            uint8_t t = all[k]; all[k] = all[k - 1u]; all[k - 1u] = t;
        }
    rv->n_due = n < REVIEW_MAX ? n : REVIEW_MAX;
    memcpy(rv->due, all, rv->n_due);
}

/* Start a scan. today: review_day_number() of the RTC date; pass_score: the
 * setting (default 80). If the log cannot be opened, the scan is "done" at
 * once with an empty list and -1 is returned.
 * 开始一次扫描。today：RTC 日期的 review_day_number()；pass_score：设置值
 * （默认 80）。如果无法打开日志，扫描立即以空列表"完成"，并返回 -1。 */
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
 * 读取最多 4 x 128 字节，拆分成行，并应用每个完整的行。每次调用的工作量有限，
 * 因此读取很长的日志时音频也不会断流。到达文件末尾时：关闭文件，生成到期列表，
 * 返回 0。rv->pos 是当前数据块的文件偏移，因此 rv->line_off（当前行开始处的
 * 文件偏移）可以按短语保存，之后由 review_item_path() 使用。没有 '\n' 的最后
 * 一行不会被应用。
 */
int review_step(review_t *rv)
{
    if (!rv->busy) return 0;
    for (int rep = 0; rep < 4; rep++) {                    /* ~512 bytes per call / 每次调用约 512 字节 */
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
                /* accept CRLF logs (edited on a PC)
                 * 接受 CRLF 换行的日志（在 PC 上编辑过） */
                if (rv->line_len && rv->line[rv->line_len - 1u] == '\r') rv->line[rv->line_len - 1u] = 0;
                if (parse_line(rv->line, &r)) add_record(rv, &r, rv->line_off);
                rv->line_len = 0;
                rv->line_off = rv->pos + (uint32_t)i + 1u;
            } else if (rv->line_len < sizeof rv->line - 1u) {
                rv->line[rv->line_len++] = c;              /* excess characters are dropped / 多余的字符被丢弃 */
            }
        }
        rv->pos += (uint32_t)got;
    }
    return 1;
}

/* The table keeps only a 16-char name, so the full path of a chosen item is
 * read back from its newest log line (it->line_off). Returns 0 and the path
 * in out[cap], or -1 (file gone, line unparsable, or path too long).
 * 表中只保存 16 个字符的名称，因此所选条目的完整路径要从它最新的一行日志
 * （it->line_off）读回。成功时返回 0 并把路径放入 out[cap]，否则返回 -1（文件
 * 不存在、行无法解析或路径过长）。 */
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
