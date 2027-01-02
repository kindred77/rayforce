// SPDX-License-Identifier: MIT
#include "internal.h"
#include <stdlib.h>
#include <string.h>

typedef struct { _Alignas(64) size_t bytes; } header;

void *vk_alloc(vk_memory *m, size_t count, size_t unit) {
    if (!count || !unit || count > (SIZE_MAX-sizeof(header)-63)/unit) return NULL;
    size_t bytes = (count*unit + sizeof(header) + 63) & ~(size_t)63;
    size_t used = atomic_load(&m->used);
    do {
        if (bytes > m->limit-used) return NULL;
    } while (!atomic_compare_exchange_weak(&m->used, &used, used+bytes));
    header *h = aligned_alloc(64, bytes);
    if (!h) {
        atomic_fetch_sub(&m->used, bytes);
        return NULL;
    }
    memset(h,0,bytes);
    h->bytes = bytes;
    size_t peak = atomic_load(&m->peak);
    while (peak < used+bytes && !atomic_compare_exchange_weak(&m->peak, &peak, used+bytes)) {}
    return h+1;
}

void vk_free(vk_memory *m, void *ptr) {
    if (!ptr) return;
    header *h = (header *)ptr-1;
    size_t bytes = h->bytes;
    free(h);
    atomic_fetch_sub(&m->used, bytes);
}

vk_memory *vk_memory_create(unsigned workers, size_t budget, size_t scratch) {
    if (!workers || workers > VK_MAX_THREADS || !scratch || scratch > SIZE_MAX-63) return NULL;
    size_t meta = sizeof(vk_memory) + workers*sizeof(vk_arena);
    size_t stride = (scratch+63) & ~(size_t)63;
    if (meta > budget || stride > (budget-meta)/workers) return NULL;
    size_t total = meta + stride*workers;
    vk_memory *m = aligned_alloc(64, total);
    if (!m) return NULL;
    atomic_init(&m->used, total);
    atomic_init(&m->peak, total);
    m->limit = budget;
    m->workers = workers;
    for (unsigned i = 0; i < workers; i++)
        m->arenas[i] = (vk_arena){(unsigned char *)m + meta + i*stride, stride, 0};
    return m;
}

void vk_memory_destroy(vk_memory *m) { free(m); }
size_t vk_reserved(const vk_memory *m) { return atomic_load(&m->used); }
size_t vk_peak(const vk_memory *m) { return atomic_load(&m->peak); }

vk_arena *vk_worker_arena(vk_memory *m, unsigned id) {
    return m && id < m->workers ? m->arenas + id : NULL;
}

void *vk_scratch(vk_arena *a, size_t bytes) {
    if (!a || !bytes || bytes > a->capacity-a->used) return NULL;
    void *result = a->data + a->used;
    a->used += (bytes+63) & ~(size_t)63;
    return result;
}

void vk_reset(vk_arena *a) { a->used = 0; }

vk_vector vk_flat(vk_type t, size_t n, const void *data, const uint64_t *valid) {
    return (vk_vector){t,VK_FLAT,n,0,valid,data,NULL};
}

vk_vector vk_constant(vk_type t, size_t n, const void *scalar, const uint64_t *valid) {
    return (vk_vector){t,VK_CONSTANT,n,0,valid,scalar,NULL};
}

vk_vector vk_dictionary(size_t n, const size_t *idx, const vk_vector *child, const uint64_t *valid) {
    return (vk_vector){child ? child->type : VK_I64,VK_DICTIONARY,n,0,valid,idx,child};
}

int vk_read(const vk_vector *v, size_t i, vk_cell *out, bool *valid) {
    if (!v || !out || !valid) return VK_INVALID;
    *out = (vk_cell){0};
    *valid = false;
    // Bound indirection even for malformed cyclic descriptors.
    for (unsigned depth = 0; depth < 64; depth++) {
        if (i >= v->rows || i > SIZE_MAX-v->offset) return VK_INVALID;
        i += v->offset;
        if (v->valid && !(v->valid[i/64] & (UINT64_C(1) << (i%64)))) return VK_OK;
        if (!v->data) return VK_INVALID;
        if (v->encoding == VK_DICTIONARY) {
            if (!v->child || v->child->type != v->type) return VK_INVALID;
            i = ((const size_t *)v->data)[i];
            v = v->child;
            continue;
        }
        if (v->encoding == VK_CONSTANT) i = 0;
        else if (v->encoding != VK_FLAT) return VK_INVALID;
        if (v->type == VK_I64) out->i = ((const int64_t *)v->data)[i];
        else if (v->type == VK_F64) out->f = ((const double *)v->data)[i];
        else return VK_INVALID;
        *valid = true;
        return VK_OK;
    }
    return VK_INVALID;
}

int vk_materialize(vk_arena *a, const vk_vector *v, vk_vector *out) {
    if (!a || !v || !out || v->rows > SIZE_MAX/sizeof(vk_cell)) return VK_INVALID;
    size_t mark = a->used, n = v->rows, bytes = ((n+63)/64)*sizeof(uint64_t);
    void *data = vk_scratch(a, n*sizeof(vk_cell));
    uint64_t *bits = vk_scratch(a, bytes);
    if (n && (!data || !bits)) { a->used = mark; return VK_NOMEM; }
    if (n) memset(bits,0,bytes);
    bool all = true;
    for (size_t i = 0; i < n; i++) {
        vk_cell c;
        bool ok;
        if (vk_read(v,i,&c,&ok)) { a->used = mark; return VK_INVALID; }
        if (ok) bits[i/64] |= UINT64_C(1) << (i%64);
        else all = false;
        if (v->type == VK_I64) ((int64_t *)data)[i] = c.i;
        else ((double *)data)[i] = ok ? c.f : 0;
    }
    *out = vk_flat(v->type,n,data,all ? NULL : bits);
    return VK_OK;
}
