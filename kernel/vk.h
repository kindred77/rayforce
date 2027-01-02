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

// Generic API. Status codes are propagated through the whole pipeline.
#include <stdbool.h>
#include <stdatomic.h>
enum { VK_OK = 0, VK_STOP = 1, VK_INVALID = -1, VK_NOMEM = -2 };
typedef enum { VK_I64, VK_F64 } vk_type;
typedef enum { VK_FLAT, VK_CONSTANT, VK_DICTIONARY } vk_encoding;
typedef union { int64_t i; double f; } vk_cell;
typedef struct vk_vector {
    vk_type type;
    vk_encoding encoding;
    size_t rows, offset;
    const uint64_t *valid; // logical bitmap, low bit first, NULL means all valid
    const void *data;      // typed values, or size_t indices for dictionary
    const struct vk_vector *child;
} vk_vector;
typedef struct { size_t rows, width; const vk_vector *cols; } vk_batch;

vk_vector vk_flat(vk_type, size_t rows, const void *data, const uint64_t *valid);
vk_vector vk_constant(vk_type, size_t rows, const void *scalar, const uint64_t *valid);
vk_vector vk_dictionary(size_t rows, const size_t *indices, const vk_vector *child,
                        const uint64_t *valid);
int vk_read(const vk_vector *, size_t row, vk_cell *, bool *valid);

typedef struct vk_memory vk_memory;
typedef struct vk_arena vk_arena;
vk_memory *vk_memory_create(unsigned workers, size_t budget, size_t scratch_per_worker);
void vk_memory_destroy(vk_memory *);
size_t vk_reserved(const vk_memory *);
size_t vk_peak(const vk_memory *);
vk_arena *vk_worker_arena(vk_memory *, unsigned worker);
void *vk_scratch(vk_arena *, size_t bytes);
void vk_reset(vk_arena *);
int vk_materialize(vk_arena *, const vk_vector *, vk_vector *flat);

// Stages may drop a batch, emit it, or emit multiple derived batches.
// Memory from the worker arena lives until the allocating callback returns.
typedef struct vk_flow vk_flow;
typedef int (*vk_operator)(void *state, vk_flow *next, const vk_batch *input);
typedef struct { vk_operator push; void *state; } vk_stage;
struct vk_flow {
    vk_arena *arena;
    unsigned worker;
    atomic_int *status;
    const vk_stage *stages;
    size_t remaining;
};

int vk_execute(vk_pool *, vk_memory *, const vk_batch *, const vk_stage *,
               size_t stage_count, atomic_int *optional_status);
int vk_emit(vk_flow *, const vk_batch *);
int vk_select(vk_flow *, const vk_batch *, const size_t *indices, size_t count);

// Hash stages support sparse signed integer keys. A group emits its key
// columns followed by nullable SUM(F64), COUNT(value), COUNT(*).
enum { VK_MAX_KEYS = 4 };
typedef struct { size_t count, col[VK_MAX_KEYS]; } vk_keys;
typedef struct vk_groups vk_groups;
typedef struct vk_join vk_join;
int vk_groups_create(vk_memory *, vk_keys, size_t value_column, vk_groups **);
int vk_groups_push(void *, vk_flow *, const vk_batch *);
int vk_groups_finish(vk_groups *, const vk_stage *, size_t, atomic_int *status);
void vk_groups_destroy(vk_groups *);

// Build columns must remain live through all probes. Output columns are
// probe columns followed by build columns. Duplicate matches are preserved.
int vk_join_create(vk_memory *, const vk_batch *build, vk_keys build_keys,
                   vk_keys probe_keys, vk_join **);
int vk_join_push(void *, vk_flow *, const vk_batch *);
void vk_join_destroy(vk_join *);
