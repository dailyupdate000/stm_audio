/*
 * dtw.h -- banded Dynamic Time Warping with 2-bit back-pointers.
 * dtw.h —— 带状动态时间规整（Dynamic Time Warping，DTW），使用 2 位回溯指针。
 *
 * Aligns sequence A (n frames, "reference") with B (m frames, "user").
 * Only cells within +-radius of the straight line from (0,0) to (n-1,m-1)
 * are evaluated. Step pattern "symmetric2" (diagonal weight 2, others 1) +
 * a small penalty on non-diagonal steps:
 *     D(i,j) = min( D(i-1,j-1) + 2d,  D(i-1,j) + d + pen,  D(i,j-1) + d + pen )
 * 将序列 A（n 帧，“参考”）与 B（m 帧，“用户”）对齐。
 * 只计算位于 (0,0) 到 (n-1,m-1) 直线两侧 +-radius 范围内的单元格。
 * 步进模式为 "symmetric2"（对角步权重 2，其余为 1），并对非对角步
 * 施加一个小的惩罚（见上式）。
 *
 * Memory: back-pointers use 2 bits per cell (16 KB for DTW_MAX_CELLS), in a
 * workspace given by dtw_set_workspace(). If n * (2*radius+1) does not fit,
 * the radius is reduced.
 * 内存：回溯指针每个单元格占 2 位（DTW_MAX_CELLS 对应 16 KB），存放在
 * 由 dtw_set_workspace() 提供的工作区中。如果 n * (2*radius+1) 放不下，
 * 会缩小 radius。
 */
#ifndef DTW_H
#define DTW_H

#include "platform.h"

#define DTW_MAX_CELLS   (64u * 1024u)    /* 16 KB of back-pointers / 16 KB 回溯指针 */
#define DTW_MAX_W       241u             /* widest band (cost rows) / 最宽的带宽（代价行） */

enum { DTW_STEP_DIAG = 0, DTW_STEP_UP = 1 /* A advances, B waits / A 前进，B 等待 */, DTW_STEP_LEFT = 2 /* B advances / B 前进 */ };

typedef float (*dtw_dist_fn)(uint32_t i, uint32_t j, void *ctx);
/* called for each cell of the optimal path, from the END back to (0,0) */
/* 对最优路径上的每个单元格调用，从终点倒序回到 (0,0) */
typedef void  (*dtw_path_fn)(uint32_t i, uint32_t j, int step, float d, void *ctx);

/* Back-pointer workspace (bytes * 4 cells). Must be set before dtw_align on
 * the target; PC builds have a built-in static one.
 * 回溯指针工作区（bytes * 4 个单元格）。在目标板上必须在调用 dtw_align
 * 之前设置；PC 构建自带一个内置的静态工作区。 */
void dtw_set_workspace(void *mem, uint32_t bytes);

/* Returns the normalised path cost (total / (n+m)), or a negative value on error. */
/* 返回归一化的路径代价（total / (n+m)），出错时返回负值。 */
float dtw_align(uint32_t n, uint32_t m, uint32_t radius, float pen,
                dtw_dist_fn dist, void *dctx, dtw_path_fn path, void *pctx);

#endif
