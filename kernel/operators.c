// SPDX-License-Identifier: MIT
// F64 product adapted from Rayforce src/ops/{expr.c,internal.h}.
// Copyright (c) 2025-2026 Anton Kundenko
#include "vk.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { _Alignas(64) double sum; } partial;
typedef struct {
    const double *a, *b;
    const vk_filter *filter;
    partial local[VK_MAX_THREADS];
} dot_state;

// Preserve ray_f64_fin's branchless finite test. No fast-math assumption.
static inline double product(double a, double b) {
    double r = a * b;
    return __builtin_fabs(r) <= DBL_MAX ? r : NAN;
}

static void dot(void *ctx, unsigned id, size_t off, size_t n) {
    dot_state *s = ctx;
    const double *a = s->a + off, *b = s->b + off;
    double sum = 0;
    #pragma omp simd reduction(+:sum)
    for (size_t i = 0; i < n; i++) sum += product(a[i], b[i]);
    s->local[id].sum += sum;
}

// Push the mask directly into the reduction. No compacted intermediate columns.
static void filtered(void *ctx, unsigned id, size_t off, size_t n) {
    dot_state *s = ctx;
    const vk_filter *f = s->filter;
    const int64_t *k = f->keys + off;
    const double *v = f->values + off, *a = s->a + off, *b = s->b + off;
    double sum = 0;
    #pragma omp simd reduction(+:sum)
    for (size_t i = 0; i < n; i++) {
        int keep = (k[i] >= f->key_lo) & (k[i] < f->key_hi)
                 & (v[i] >= f->value_lo) & (v[i] < f->value_hi);
        sum += keep ? product(a[i], b[i]) : 0;
    }
    s->local[id].sum += sum;
}

static double combine(const partial *local, unsigned threads) {
    double sum = 0;
    for (unsigned i = 0; i < threads; i++) sum += local[i].sum;
    return sum;
}

int vk_dot(vk_pool *p, size_t rows, const double *a, const double *b,
           const vk_filter *f, double *result) {
    if (!p || !result || (rows && (!a || !b || (f && (!f->keys || !f->values))))) return -1;
    dot_state s = {.a=a, .b=b, .filter=f};
    if (vk_scan(p, rows, f ? filtered : dot, &s)) return -1;
    *result = combine(s.local, vk_threads(p));
    return 0;
}

typedef struct {
    const int64_t *keys;
    const double *values;
    size_t domain, stride;
    double *sums;
    unsigned char *seen;
    int invalid[VK_MAX_THREADS];
} group_state;

static void group(void *ctx, unsigned id, size_t off, size_t n) {
    group_state *s = ctx;
    const int64_t *keys = s->keys + off;
    const double *v = s->values + off;
    double *sums = s->sums + s->stride * id;
    unsigned char *seen = s->seen + s->stride * id;
    // A nonempty group summing to zero must contain a nonpositive
    // input. Only those inputs need a second random write for presence.
    for (size_t i = 0; i < n; i++) {
        uint64_t k = (uint64_t)keys[i];
        if (k >= s->domain) { s->invalid[id] = 1; return; }
        sums[k] += v[i];
        if (v[i] <= 0) seen[k] = 1;
    }
}

int vk_group_sum(vk_pool *p, size_t rows, const int64_t *keys, const double *values,
                 size_t domain, int64_t *out_keys, double *out_values, size_t *count) {
    if (!p || !count || !domain || !out_keys || !out_values || (rows && (!keys || !values))) return -1;
    unsigned threads = vk_threads(p);
    if (domain > SIZE_MAX / sizeof(double) / threads) return -1;
    // Even a tiny group dictionary gets private cache lines. Extra padding
    // keeps the last and first entries apart for unaligned calloc results.
    size_t stride = domain + 64;
    if (stride > SIZE_MAX / sizeof(double) / threads) return -1;
    group_state s = {.keys=keys, .values=values, .domain=domain, .stride=stride};
    s.sums = calloc(threads * s.stride, sizeof(double));
    s.seen = calloc(threads * stride, 1);
    int rc = -1;
    if (!s.sums || !s.seen || vk_scan(p, rows, group, &s)) goto done;
    for (unsigned t = 0; t < threads; t++) if (s.invalid[t]) goto done;
    for (unsigned t = 1; t < threads; t++) {
        for (size_t i = 0; i < domain; i++) {
            s.sums[i] += s.sums[t * s.stride + i];
            s.seen[i] |= s.seen[t * stride + i];
        }
    }
    size_t used = 0;
    for (size_t i = 0; i < domain; i++) {
        if (!s.seen[i] && s.sums[i] == 0) continue;
        out_keys[used] = (int64_t)i;
        out_values[used++] = s.sums[i];
    }
    *count = used;
    rc = 0;
done:
    free(s.sums);
    free(s.seen);
    return rc;
}

typedef struct {
    const int64_t *keys;
    const double *lookup;
    size_t domain;
    partial local[VK_MAX_THREADS];
} join_state;

static void probe(void *ctx, unsigned id, size_t off, size_t n) {
    join_state *s = ctx;
    const int64_t *keys = s->keys + off;
    double sum = 0;
    #pragma omp simd reduction(+:sum)
    for (size_t i = 0; i < n; i++) {
        uint64_t k = (uint64_t)keys[i];
        sum += k < s->domain ? s->lookup[k] : 0;
    }
    s->local[id].sum += sum;
}

int vk_join_sum(vk_pool *p, size_t rows, const int64_t *keys, size_t dim_rows,
                const int64_t *dim_keys, const double *weights, size_t domain, double *result) {
    if (!p || !result || !domain || domain > SIZE_MAX / sizeof(double) || dim_rows > domain ||
        (rows && !keys) || (dim_rows && (!dim_keys || !weights))) return -1;
    // A missing key contributes zero for this SUM. Track duplicates separately.
    double *lookup = calloc(domain, sizeof(double));
    unsigned char *seen = calloc(domain, 1);
    int rc = -1;
    if (!lookup || !seen) goto done;
    for (size_t i = 0; i < dim_rows; i++) {
        uint64_t k = (uint64_t)dim_keys[i];
        if (k >= domain || seen[k]) goto done;
        seen[k] = 1;
        lookup[k] = weights[i];
    }
    join_state s = {.keys=keys, .lookup=lookup, .domain=domain};
    rc = vk_scan(p, rows, probe, &s);
    if (!rc) *result = combine(s.local, vk_threads(p));
done:
    free(lookup);
    free(seen);
    return rc;
}
