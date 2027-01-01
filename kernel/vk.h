// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { VK_BATCH = 1024, VK_GRAIN = 32 * VK_BATCH, VK_MAX_THREADS = 64 };
typedef struct vk_pool vk_pool;

// The caller participates as worker zero. Single driver, no nested scans.
// Sink owns per-worker state. The slice [offset, offset+count) is borrowed.
typedef void (*vk_sink)(void *context, unsigned worker, size_t offset, size_t count);
vk_pool *vk_create(unsigned threads);
void vk_destroy(vk_pool *pool);
unsigned vk_threads(const vk_pool *pool);
int vk_scan(vk_pool *pool, size_t rows, vk_sink push, void *context);

// Borrowed flat columns. No NULLs. Floating point reductions can reassociate.
typedef struct {
    const int64_t *keys;
    const double *values;
    int64_t key_lo, key_hi;  // half-open
    double value_lo, value_hi;
} vk_filter;

int vk_dot(vk_pool *, size_t rows, const double *a, const double *b,
           const vk_filter *optional_filter, double *result);

// Dense keys in [0, domain). Output capacity must be at least domain.
// Sorted output includes groups whose sum is zero.
int vk_group_sum(vk_pool *, size_t rows, const int64_t *keys, const double *values,
                 size_t domain, int64_t *out_keys, double *out_values, size_t *count);

// Unique dimension keys in [0, domain). Ignore unmatched fact keys.
// Empty sums return zero. Invalid inputs and allocation failures return -1.
int vk_join_sum(vk_pool *, size_t rows, const int64_t *keys, size_t dim_rows,
                const int64_t *dim_keys, const double *weights, size_t domain, double *result);
