/* SPDX-License-Identifier: Apache-2.0 */
#ifndef VKSPLAT_RATTLE_H
#define VKSPLAT_RATTLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Preconditions for batch distance functions:
 * - px_ptr, py_ptr, pz_ptr, out_ptr are non-NULL (for len > 0) and non-aliasing.
 * - px_len == py_len == pz_len == out_len.
 */
void vksplat_rattle_dist3_batch_base(
    const float *px_ptr, size_t px_len,
    const float *py_ptr, size_t py_len,
    const float *pz_ptr, size_t pz_len,
    float qx, float qy, float qz,
    float *out_ptr, size_t out_len
);

void vksplat_rattle_dist2_batch_opt(
    const float *px_ptr, size_t px_len,
    const float *py_ptr, size_t py_len,
    const float *pz_ptr, size_t pz_len,
    float qx, float qy, float qz,
    float *out_ptr, size_t out_len
);

/*
 * Preconditions for min-distance functions:
 * - px_len > 0 and px_len == py_len == pz_len.
 * - All pointers non-NULL.
 */
float vksplat_rattle_min_dist_base(
    const float *px_ptr, size_t px_len,
    const float *py_ptr, size_t py_len,
    const float *pz_ptr, size_t pz_len,
    float qx, float qy, float qz
);

float vksplat_rattle_min_dist_opt(
    const float *px_ptr, size_t px_len,
    const float *py_ptr, size_t py_len,
    const float *pz_ptr, size_t pz_len,
    float qx, float qy, float qz
);

/*
 * Preconditions for in-place KD-tree quickselect:
 * - items_ptr non-NULL, lo <= target < hi <= items_len.
 * - Upper 32 bits of each u64 hold the sort key; lower 32 bits hold the original point index.
 */
void vksplat_rattle_kd_select_nth_opt(
    uint64_t *items_ptr, size_t items_len,
    size_t lo, size_t hi, size_t target
);

#ifdef __cplusplus
}
#endif

#endif /* VKSPLAT_RATTLE_H */
