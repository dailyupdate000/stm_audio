/* dtw.c -- see dtw.h / 参见 dtw.h */
/*
 * Banded Dynamic Time Warping (DTW) for the practice comparison.
 * 用于练习比对的带状动态时间规整（Dynamic Time Warping，DTW）。
 *
 * Place in the pipeline:
 *   features.c (log-mel frames) -> vad.c (trim silence) -> compare.c
 *   (normalise, global speed map) -> dtw_align() HERE -> compare.c walks the
 *   returned path to find wrong parts and the score -> intonation.c reuses
 *   the same path for the melody check.
 * 在处理流水线中的位置：
 *   features.c（log-mel 帧）-> vad.c（裁掉静音）-> compare.c（归一化、
 *   全局语速映射）-> 此处的 dtw_align() -> compare.c 沿返回的路径找出错误
 *   部分并计算得分 -> intonation.c 复用同一条路径做旋律检查。
 *
 * What it computes: the cheapest monotonic path through the n x m grid of
 * (reference frame i, user frame j), where each cell costs dist(i, j) (the
 * caller's local distance, see compare.c). Recurrence ("symmetric2" + a
 * penalty on non-diagonal steps):
 * 计算内容：在由 (参考帧 i, 用户帧 j) 构成的 n x m 网格中寻找代价最小的
 * 单调路径，每个格子的代价为 dist(i, j)（调用者提供的局部距离，见
 * compare.c）。递推式（"symmetric2" + 对非对角步的惩罚）：
 *
 *     D(i,j) = min( D(i-1,j-1) + 2d,          diagonal: both advance
 *                   D(i-1,j)   + d + pen,     UP:   reference advances, user waits
 *                   D(i,j-1)   + d + pen )    LEFT: user advances, reference waits
 *
 * 上式中：diagonal（对角）= 两者同时前进；UP（向上）= 参考前进、用户等待；
 * LEFT（向左）= 用户前进、参考等待。
 *
 * With weight 2 on the diagonal, every path from (0,0) to (n-1,m-1) has a
 * total weight of n + m (ignoring the penalties), so total / (n + m) is a
 * mean cost per step that can be compared across phrases of any length.
 * 对角步权重为 2 时，从 (0,0) 到 (n-1,m-1) 的每条路径总权重都是 n + m
 * （不计惩罚），因此 total / (n + m) 是每步的平均代价，可在任意长度的
 * 句子之间比较。
 *
 * Memory (the key design choice):
 *   - Cost values: only two rows are kept (s_row_a / s_row_b, "rolling rows"),
 *     2 x DTW_MAX_W floats = ~1.9 KB. Row i only needs row i-1.
 *   - Back-pointers: one 2-bit code per band cell (DIAG/UP/LEFT), packed 4 per
 *     byte. 64 K cells = 16 KB. On the target this RAM is borrowed from the
 *     audio engine while playback is paused, so it costs no permanent SRAM.
 *   - Only a band of width W = 2R+1 around the straight line from (0,0) to
 *     (n-1,m-1) is evaluated (Sakoe-Chiba style), so time and memory are
 *     O(n * W) instead of O(n * m).
 * 内存（关键的设计选择）：
 *   - 代价值：只保留两行（s_row_a / s_row_b，"滚动行"），
 *     2 x DTW_MAX_W 个 float = 约 1.9 KB。第 i 行只需要第 i-1 行。
 *   - 回溯指针：带内每个格子一个 2 位编码（DIAG/UP/LEFT），每字节打包 4 个。
 *     64 K 个格子 = 16 KB。在目标板上，这块 RAM 是在播放暂停期间向音频引擎
 *     借用的，因此不占用常驻 SRAM。
 *   - 只计算沿 (0,0) 到 (n-1,m-1) 直线、宽度为 W = 2R+1 的带（Sakoe-Chiba
 *     方式），因此时间和内存为 O(n * W)，而不是 O(n * m)。
 *
 * The band can be narrow because compare.c first maps the user frames
 * linearly onto the reference length (it calls dtw_align(n, n, ...)), so only
 * *local* timing differences remain and the true path stays near the diagonal.
 * 带可以很窄，因为 compare.c 会先把用户帧线性映射到参考长度（它调用
 * dtw_align(n, n, ...)），因此只剩下*局部*的时间差异，真实路径会保持在
 * 对角线附近。
 */
#include "dtw.h"
#include <string.h>

/* Back-pointer memory (2 bits per cell). On the target it is lent by the
 * audio engine while playback is paused (see engine_scratch()), saving 16 KB
 * of SRAM; PC builds use a static array.
 * 回溯指针内存（每格 2 位）。在目标板上由音频引擎在播放暂停期间借出（见
 * engine_scratch()），节省 16 KB SRAM；PC 构建使用静态数组。 */
#if defined(HOST_BUILD)
static uint8_t   s_bp_static[DTW_MAX_CELLS / 4u];
static uint8_t  *s_bp = s_bp_static;
static uint32_t  s_bp_cells = DTW_MAX_CELLS;
#else
static uint8_t  *s_bp;
static uint32_t  s_bp_cells;
#endif

/* Give DTW its back-pointer workspace: `bytes` bytes hold bytes * 4 cells.
 * Must be called before dtw_align() on the target (s_bp is NULL until then).
 * PITFALL: the memory belongs to the audio engine; it must not play audio
 * while dtw_align() runs, or the back-pointers get overwritten.
 * 为 DTW 提供回溯指针工作区：`bytes` 字节可容纳 bytes * 4 个格子。
 * 在目标板上必须在 dtw_align() 之前调用（在此之前 s_bp 为 NULL）。
 * 陷阱：这块内存属于音频引擎；dtw_align() 运行期间不能播放音频，否则回溯
 * 指针会被覆盖。 */
void dtw_set_workspace(void *mem, uint32_t bytes)
{
    s_bp = (uint8_t *)mem;
    s_bp_cells = bytes * 4u;
}
/* Rolling cost rows. Index k in a row means column j = lo + k of that row,
 * i.e. each row is stored relative to its own band start, not to column 0.
 * 滚动代价行。行中的索引 k 表示该行的第 j = lo + k 列，即每行相对于自身
 * 带的起点存储，而不是相对于第 0 列。 */
static float s_row_a[DTW_MAX_W], s_row_b[DTW_MAX_W];

/* "Unreachable" cost. Deliberately below FLT_MAX (~3.4e38) so that
 * DTW_INF + d is still a finite float and the comparisons keep working.
 * "不可达"代价。故意取得比 FLT_MAX（约 3.4e38）小，使 DTW_INF + d 仍是有限
 * 的 float，比较运算照常有效。 */
#define DTW_INF 3.0e38f

/* n, m: grid size (reference, user frames); R: band radius in user frames;
 * W = 2R + 1: most cells per row, and the row stride of the back-pointers.
 * n、m：网格大小（参考帧数、用户帧数）；R：以用户帧计的带半径；
 * W = 2R + 1：每行最多的格子数，也是回溯指针的行步长。 */
typedef struct { uint32_t n, m, R, W; } band_t;

/* First column of row i that lies inside the band.
 * jc = round(i * (m-1) / (n-1)) is the diagonal's column at row i (adding
 * (n-1)/2 before the integer division rounds to nearest; uint64_t avoids
 * overflow of i * (m-1)). The band is jc - R ... jc + R, clamped to the grid.
 * Row n-1 has jc = m-1, so the end cell is inside the band (when n > 1).
 * 第 i 行中位于带内的第一列。
 * jc = round(i * (m-1) / (n-1)) 是对角线在第 i 行的列号（整数除法前加上
 * (n-1)/2 实现四舍五入；uint64_t 避免 i * (m-1) 溢出）。带的范围是
 * jc - R ... jc + R，并限制在网格内。
 * 第 n-1 行的 jc = m-1，因此终点格子位于带内（当 n > 1 时）。 */
static inline uint32_t band_lo(const band_t *b, uint32_t i)
{
    uint32_t jc = (b->n > 1u) ? (uint32_t)(((uint64_t)i * (b->m - 1u) + (b->n - 1u) / 2u) / (b->n - 1u)) : 0u;
    return jc > b->R ? jc - b->R : 0u;
}
/* Last column of row i inside the band (same centre jc, clamped to m-1). */
/* 第 i 行中位于带内的最后一列（中心同为 jc，限制在 m-1 以内）。 */
static inline uint32_t band_hi(const band_t *b, uint32_t i)       /* inclusive / 包含该列 */
{
    uint32_t jc = (b->n > 1u) ? (uint32_t)(((uint64_t)i * (b->m - 1u) + (b->n - 1u) / 2u) / (b->n - 1u)) : 0u;
    uint32_t hi = jc + b->R;
    return hi > b->m - 1u ? b->m - 1u : hi;
}

/* 2-bit back-pointer packing: cell c lives in byte c / 4 (c >> 2), at bits
 * 2*(c % 4) and 2*(c % 4) + 1. Values are DTW_STEP_DIAG/UP/LEFT (0..2); code
 * 3 is unused. The cell number is i * W + (j - lo(i)): every row reserves W
 * slots, even where the band is clipped at the grid edge.
 * 2 位回溯指针打包：格子 c 位于字节 c / 4（c >> 2）中的第 2*(c % 4) 和
 * 2*(c % 4) + 1 位。取值为 DTW_STEP_DIAG/UP/LEFT（0..2）；编码 3 未使用。
 * 格子编号为 i * W + (j - lo(i))：每行都预留 W 个位置，即使带在网格边缘
 * 被裁掉也是如此。 */
static inline void bp_set(uint32_t cell, uint32_t v)
{
    uint32_t sh = (cell & 3u) * 2u;
    /* clear the 2 bits of this cell, then OR in the new code */
    /* 先清除该格子的 2 位，再或上新的编码 */
    s_bp[cell >> 2] = (uint8_t)((s_bp[cell >> 2] & ~(3u << sh)) | (v << sh));
}
static inline uint32_t bp_get(uint32_t cell) { return (s_bp[cell >> 2] >> ((cell & 3u) * 2u)) & 3u; }

/*
 * Align reference (n frames) with user (m frames).
 *   radius: requested band half-width in user frames (compare.c passes n/6
 *           clamped to 15..120). It may be widened (to connect rows) or
 *           shrunk (to fit the workspace and DTW_MAX_W).
 *   pen:    extra cost of an UP or LEFT step (compare.c: step_penalty = 2.0,
 *           i.e. 1 dB in the 0.5 dB feature units).
 *   dist:   local distance callback; called once per band cell in the forward
 *           pass and once more per path cell while backtracking.
 *   path:   optional callback; receives the optimal path from (n-1,m-1) BACK
 *           to (0,0), i.e. in reverse time order.
 * Returns total cost / (n + m) (mean cost per step, in the units of dist),
 * or a negative error: -1 empty input, -2 band does not fit the workspace
 * (or, for n == 1, does not reach column m-1),
 * -3 end cell unreachable (band too narrow), -4 no workspace set.
 * 把参考（n 帧）与用户（m 帧）对齐。
 *   radius：请求的带半宽，以用户帧计（compare.c 传入 n/6，限制在
 *           15..120）。它可能被加宽（为了连通各行）或缩小（为了放进工作区
 *           和 DTW_MAX_W）。
 *   pen：   UP 或 LEFT 步的额外代价（compare.c：step_penalty = 2.0，
 *           即以 0.5 dB 为单位的特征中的 1 dB）。
 *   dist：  局部距离回调；前向计算时对带内每个格子调用一次，回溯时对路径上
 *           每个格子再调用一次。
 *   path：  可选回调；接收从 (n-1,m-1) 反向到 (0,0) 的最优路径，即按时间
 *           倒序。
 * 返回 total cost / (n + m)（每步平均代价，单位同 dist），或负的错误码：
 * -1 输入为空，-2 带放不进工作区（或当 n == 1 时到达不了第 m-1 列），
 * -3 终点格子不可达（带太窄），-4 未设置工作区。
 */
float dtw_align(uint32_t n, uint32_t m, uint32_t radius, float pen,
                dtw_dist_fn dist, void *dctx, dtw_path_fn path, void *pctx)
{
    if (n == 0u || m == 0u) return -1.0f;
    if (!s_bp) return -4.0f;
    band_t b = { n, m, radius, 0 };
    /* the band must be wide enough to connect rows when slopes differ */
    /* 斜率不同时，带必须足够宽才能连通各行 */
    /* From row i to i+1 the band centre moves right by up to ceil(m/n)
     * columns. With R >= slope + 1 the bands of neighbouring rows overlap,
     * so a path can always continue from one row to the next.
     * 从第 i 行到第 i+1 行，带中心最多向右移动 ceil(m/n) 列。当
     * R >= slope + 1 时，相邻行的带相互重叠，因此路径总能从一行延续到下一行。 */
    uint32_t slope = (m + n - 1u) / n;
    if (b.R < slope + 1u) b.R = slope + 1u;
    /* Shrink the band until n rows of W cells fit the back-pointer workspace
     * and one row fits the cost buffers. Example: n = 600 frames (12 s) and
     * 64 K cells allow W <= 109, so R <= 54 (about +-1.1 s of local timing
     * slack). If this undoes the widening above, rows may disconnect and
     * the result is -3.
     * 缩小带宽，直到 n 行、每行 W 个格子能放进回溯指针工作区，且一行能放进
     * 代价缓冲区。例：n = 600 帧（12 s）、64 K 个格子时允许 W <= 109，因此
     * R <= 54（约 +-1.1 s 的局部时间余量）。如果这一步抵消了上面的加宽，
     * 各行可能不再连通，结果为 -3。 */
    while (b.R > 1u && (n * (2u * b.R + 1u) > s_bp_cells || 2u * b.R + 1u > DTW_MAX_W)) b.R--;
    b.W = 2u * b.R + 1u;
    if (n * b.W > s_bp_cells) return -2.0f;
    /* The end cell (n-1, m-1) must lie inside the last row's band. For n > 1
     * it always does (jc = m-1 there); for n == 1 the band is centred on
     * column 0, and reading prev[m-1] below would overrun the row buffer.
     * 终点格子 (n-1, m-1) 必须位于最后一行的带内。n > 1 时总是成立（那里
     * jc = m-1）；n == 1 时带以第 0 列为中心，下面读取 prev[m-1] 会越过行
     * 缓冲区。 */
    if (band_hi(&b, n - 1u) != m - 1u) return -2.0f;

    float *prev = s_row_a, *cur = s_row_b;
    uint32_t prev_lo = 0, prev_hi = 0;      /* band limits of row i-1 / 第 i-1 行的带边界 */

    /* Forward pass, row by row (i = reference frame). */
    /* 前向计算，逐行进行（i = 参考帧）。 */
    for (uint32_t i = 0; i < n; i++) {
        uint32_t lo = band_lo(&b, i), hi = band_hi(&b, i);
        for (uint32_t j = lo; j <= hi; j++) {
            float d = dist(i, j, dctx);
            float best = DTW_INF;
            uint32_t step = DTW_STEP_DIAG;
            if (i == 0u && j == 0u) {
                /* Start cell counts as a diagonal step (2d), so that every
                 * path's weights add up to exactly n + m.
                 * 起点格子按对角步计（2d），使每条路径的权重之和恰好为 n + m。 */
                best = 2.0f * d;
            } else {
                /* A predecessor is used only if it lies inside its row's band;
                 * cells outside were never computed. prev[] is indexed from
                 * prev_lo, cur[] from lo.
                 * 只有位于其所在行带内的前驱才会被使用；带外的格子从未计算过。
                 * prev[] 从 prev_lo 开始索引，cur[] 从 lo 开始索引。 */
                if (i > 0u && j > 0u && j - 1u >= prev_lo && j - 1u <= prev_hi) {
                    float v = prev[j - 1u - prev_lo] + 2.0f * d;
                    if (v < best) { best = v; step = DTW_STEP_DIAG; }
                }
                if (i > 0u && j >= prev_lo && j <= prev_hi) {
                    float v = prev[j - prev_lo] + d + pen;
                    if (v < best) { best = v; step = DTW_STEP_UP; }
                }
                if (j > lo) {
                    float v = cur[j - 1u - lo] + d + pen;
                    if (v < best) { best = v; step = DTW_STEP_LEFT; }
                }
                /* Ties keep the earlier candidate (strict '<'): DIAG beats UP
                 * beats LEFT, so equal-cost paths prefer the diagonal.
                 * 代价相等时保留先出现的候选（严格的 '<'）：DIAG 优先于 UP，
                 * UP 优先于 LEFT，因此等代价路径偏向对角线。 */
            }
            cur[j - lo] = best;
            bp_set(i * b.W + (j - lo), step);
        }
        /* Rolling rows: this row becomes "previous"; the old previous row is
         * reused as scratch for the next one.
         * 滚动行：本行变成"上一行"；旧的上一行被复用为下一行的临时空间。 */
        float *t = prev; prev = cur; cur = t;
        prev_lo = lo;
        prev_hi = hi;
    }

    /* After the loop `prev` holds row n-1; read the end cell (n-1, m-1). */
    /* 循环结束后 `prev` 中是第 n-1 行；读取终点格子 (n-1, m-1)。 */
    float total = prev[(m - 1u) - prev_lo];
    if (total >= DTW_INF) return -3.0f;

    /* backtrack */
    /* 回溯 */
    /* Follow the stored 2-bit steps from the end cell back to (0,0). The
     * local distance is recomputed with dist() instead of being stored,
     * which saves n * W floats of RAM for ~n + m extra calls.
     * 沿着保存的 2 位步骤从终点格子回到 (0,0)。局部距离用 dist() 重新计算，
     * 而不是保存下来，这样以约 n + m 次额外调用为代价，节省了 n * W 个
     * float 的 RAM。 */
    uint32_t i = n - 1u, j = m - 1u;
    for (;;) {
        uint32_t lo = band_lo(&b, i);
        uint32_t step = bp_get(i * b.W + (j - lo));
        if (path) path(i, j, (i == 0u && j == 0u) ? DTW_STEP_DIAG : (int)step, dist(i, j, dctx), pctx);
        if (i == 0u && j == 0u) break;
        if (step == DTW_STEP_DIAG)    { i--; j--; }
        else if (step == DTW_STEP_UP) { i--; }
        else                          { j--; }
    }
    /* HINT: to debug an odd alignment, log (i, j) in the path callback. A
     * path that hugs the band edge (|j - jc| close to R) means the band was
     * too narrow for this attempt's timing; long UP/LEFT runs mean the path
     * "waited" - raise pen (step_penalty) to discourage that.
     * 提示：要调试异常的对齐结果，可在 path 回调中记录 (i, j)。如果路径紧贴
     * 带的边缘（|j - jc| 接近 R），说明带对这次尝试的节奏来说太窄了；如果
     * 出现长串的 UP/LEFT，说明路径在"等待" —— 调高 pen（step_penalty）来
     * 抑制这种情况。 */
    return total / (float)(n + m);
}
