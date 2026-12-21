/*
 * dtw.h -- banded Dynamic Time Warping with 2-bit back-pointers.
 *
 * Aligns sequence A (n frames, "reference") with B (m frames, "user").
 * Only cells within +-radius of the straight line from (0,0) to (n-1,m-1)
 * are evaluated. Step pattern "symmetric2" (diagonal weight 2, others 1) +
 * a small penalty on non-diagonal steps:
 *     D(i,j) = min( D(i-1,j-1) + 2d,  D(i-1,j) + d + pen,  D(i,j-1) + d + pen )
 *
 * Memory: back-pointers use 2 bits per cell (16 KB for DTW_MAX_CELLS), in a
 * workspace given by dtw_set_workspace(). If n * (2*radius+1) does not fit,
 * the radius is reduced.
 */
#ifndef DTW_H
#define DTW_H

#include "platform.h"

#define DTW_MAX_CELLS   (64u * 1024u)    /* 16 KB of back-pointers */
#define DTW_MAX_W       241u             /* widest band (cost rows) */

enum { DTW_STEP_DIAG = 0, DTW_STEP_UP = 1 /* A advances, B waits */, DTW_STEP_LEFT = 2 /* B advances */ };

typedef float (*dtw_dist_fn)(uint32_t i, uint32_t j, void *ctx);
/* called for each cell of the optimal path, from the END back to (0,0) */
typedef void  (*dtw_path_fn)(uint32_t i, uint32_t j, int step, float d, void *ctx);

/* Back-pointer workspace (bytes * 4 cells). Must be set before dtw_align on
 * the target; PC builds have a built-in static one. */
void dtw_set_workspace(void *mem, uint32_t bytes);

/* Returns the normalised path cost (total / (n+m)), or a negative value on error. */
float dtw_align(uint32_t n, uint32_t m, uint32_t radius, float pen,
                dtw_dist_fn dist, void *dctx, dtw_path_fn path, void *pctx);

#endif
