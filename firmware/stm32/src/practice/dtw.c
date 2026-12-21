/* dtw.c -- see dtw.h */
/*
 * Banded Dynamic Time Warping (DTW) for the practice comparison.
 *
 * Place in the pipeline:
 *   features.c (log-mel frames) -> vad.c (trim silence) -> compare.c
 *   (normalise, global speed map) -> dtw_align() HERE -> compare.c walks the
 *   returned path to find wrong parts and the score -> intonation.c reuses
 *   the same path for the melody check.
 *
 * What it computes: the cheapest monotonic path through the n x m grid of
 * (reference frame i, user frame j), where each cell costs dist(i, j) (the
 * caller's local distance, see compare.c). Recurrence ("symmetric2" + a
 * penalty on non-diagonal steps):
 *
 *     D(i,j) = min( D(i-1,j-1) + 2d,          diagonal: both advance
 *                   D(i-1,j)   + d + pen,     UP:   reference advances, user waits
 *                   D(i,j-1)   + d + pen )    LEFT: user advances, reference waits
 *
 * With weight 2 on the diagonal, every path from (0,0) to (n-1,m-1) has a
 * total weight of n + m (ignoring the penalties), so total / (n + m) is a
 * mean cost per step that can be compared across phrases of any length.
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
 *
 * The band can be narrow because compare.c first maps the user frames
 * linearly onto the reference length (it calls dtw_align(n, n, ...)), so only
 * *local* timing differences remain and the true path stays near the diagonal.
 */
#include "dtw.h"
#include <string.h>

/* Back-pointer memory (2 bits per cell). On the target it is lent by the
 * audio engine while playback is paused (see engine_scratch()), saving 16 KB
 * of SRAM; PC builds use a static array. */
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
 * while dtw_align() runs, or the back-pointers get overwritten. */
void dtw_set_workspace(void *mem, uint32_t bytes)
{
    s_bp = (uint8_t *)mem;
    s_bp_cells = bytes * 4u;
}
/* Rolling cost rows. Index k in a row means column j = lo + k of that row,
 * i.e. each row is stored relative to its own band start, not to column 0. */
static float s_row_a[DTW_MAX_W], s_row_b[DTW_MAX_W];

/* "Unreachable" cost. Deliberately below FLT_MAX (~3.4e38) so that
 * DTW_INF + d is still a finite float and the comparisons keep working. */
#define DTW_INF 3.0e38f

/* n, m: grid size (reference, user frames); R: band radius in user frames;
 * W = 2R + 1: most cells per row, and the row stride of the back-pointers. */
typedef struct { uint32_t n, m, R, W; } band_t;

/* First column of row i that lies inside the band.
 * jc = round(i * (m-1) / (n-1)) is the diagonal's column at row i (adding
 * (n-1)/2 before the integer division rounds to nearest; uint64_t avoids
 * overflow of i * (m-1)). The band is jc - R ... jc + R, clamped to the grid.
 * Row n-1 has jc = m-1, so the end cell is inside the band (when n > 1). */
static inline uint32_t band_lo(const band_t *b, uint32_t i)
{
    uint32_t jc = (b->n > 1u) ? (uint32_t)(((uint64_t)i * (b->m - 1u) + (b->n - 1u) / 2u) / (b->n - 1u)) : 0u;
    return jc > b->R ? jc - b->R : 0u;
}
/* Last column of row i inside the band (same centre jc, clamped to m-1). */
static inline uint32_t band_hi(const band_t *b, uint32_t i)       /* inclusive */
{
    uint32_t jc = (b->n > 1u) ? (uint32_t)(((uint64_t)i * (b->m - 1u) + (b->n - 1u) / 2u) / (b->n - 1u)) : 0u;
    uint32_t hi = jc + b->R;
    return hi > b->m - 1u ? b->m - 1u : hi;
}

/* 2-bit back-pointer packing: cell c lives in byte c / 4 (c >> 2), at bits
 * 2*(c % 4) and 2*(c % 4) + 1. Values are DTW_STEP_DIAG/UP/LEFT (0..2); code
 * 3 is unused. The cell number is i * W + (j - lo(i)): every row reserves W
 * slots, even where the band is clipped at the grid edge. */
static inline void bp_set(uint32_t cell, uint32_t v)
{
    uint32_t sh = (cell & 3u) * 2u;
    /* clear the 2 bits of this cell, then OR in the new code */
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
 */
float dtw_align(uint32_t n, uint32_t m, uint32_t radius, float pen,
                dtw_dist_fn dist, void *dctx, dtw_path_fn path, void *pctx)
{
    if (n == 0u || m == 0u) return -1.0f;
    if (!s_bp) return -4.0f;
    band_t b = { n, m, radius, 0 };
    /* the band must be wide enough to connect rows when slopes differ */
    /* From row i to i+1 the band centre moves right by up to ceil(m/n)
     * columns. With R >= slope + 1 the bands of neighbouring rows overlap,
     * so a path can always continue from one row to the next. */
    uint32_t slope = (m + n - 1u) / n;
    if (b.R < slope + 1u) b.R = slope + 1u;
    /* Shrink the band until n rows of W cells fit the back-pointer workspace
     * and one row fits the cost buffers. Example: n = 600 frames (12 s) and
     * 64 K cells allow W <= 109, so R <= 54 (about +-1.1 s of local timing
     * slack). If this undoes the widening above, rows may disconnect and
     * the result is -3. */
    while (b.R > 1u && (n * (2u * b.R + 1u) > s_bp_cells || 2u * b.R + 1u > DTW_MAX_W)) b.R--;
    b.W = 2u * b.R + 1u;
    if (n * b.W > s_bp_cells) return -2.0f;
    /* The end cell (n-1, m-1) must lie inside the last row's band. For n > 1
     * it always does (jc = m-1 there); for n == 1 the band is centred on
     * column 0, and reading prev[m-1] below would overrun the row buffer. */
    if (band_hi(&b, n - 1u) != m - 1u) return -2.0f;

    float *prev = s_row_a, *cur = s_row_b;
    uint32_t prev_lo = 0, prev_hi = 0;      /* band limits of row i-1 */

    /* Forward pass, row by row (i = reference frame). */
    for (uint32_t i = 0; i < n; i++) {
        uint32_t lo = band_lo(&b, i), hi = band_hi(&b, i);
        for (uint32_t j = lo; j <= hi; j++) {
            float d = dist(i, j, dctx);
            float best = DTW_INF;
            uint32_t step = DTW_STEP_DIAG;
            if (i == 0u && j == 0u) {
                /* Start cell counts as a diagonal step (2d), so that every
                 * path's weights add up to exactly n + m. */
                best = 2.0f * d;
            } else {
                /* A predecessor is used only if it lies inside its row's band;
                 * cells outside were never computed. prev[] is indexed from
                 * prev_lo, cur[] from lo. */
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
                 * beats LEFT, so equal-cost paths prefer the diagonal. */
            }
            cur[j - lo] = best;
            bp_set(i * b.W + (j - lo), step);
        }
        /* Rolling rows: this row becomes "previous"; the old previous row is
         * reused as scratch for the next one. */
        float *t = prev; prev = cur; cur = t;
        prev_lo = lo;
        prev_hi = hi;
    }

    /* After the loop `prev` holds row n-1; read the end cell (n-1, m-1). */
    float total = prev[(m - 1u) - prev_lo];
    if (total >= DTW_INF) return -3.0f;

    /* backtrack */
    /* Follow the stored 2-bit steps from the end cell back to (0,0). The
     * local distance is recomputed with dist() instead of being stored,
     * which saves n * W floats of RAM for ~n + m extra calls. */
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
     * "waited" - raise pen (step_penalty) to discourage that. */
    return total / (float)(n + m);
}
