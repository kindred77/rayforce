// SPDX-License-Identifier: MIT
#include "internal.h"

int vk_validate(const vk_batch *b) {
    if (!b || !b->cols || !b->width || b->width > SIZE_MAX/sizeof(vk_vector)) return VK_INVALID;
    for (size_t j = 0; j < b->width; j++) {
        const vk_vector *v = b->cols+j;
        if (v->rows != b->rows || v->offset > SIZE_MAX-b->rows ||
            (v->type != VK_I64 && v->type != VK_F64) ||
            (v->encoding != VK_FLAT && v->encoding != VK_CONSTANT && v->encoding != VK_DICTIONARY) ||
            (v->encoding == VK_DICTIONARY && !v->child) || (b->rows && !v->data))
            return VK_INVALID;
    }
    return VK_OK;
}

static int stop(atomic_int *status, int rc) {
    int ok = VK_OK;
    atomic_compare_exchange_strong(status,&ok,rc);
    return atomic_load(status);
}

int vk_emit(vk_flow *flow, const vk_batch *b) {
    int rc = atomic_load(flow->status);
    if (rc) return rc;
    if (vk_validate(b) || b->rows > VK_BATCH) return stop(flow->status,VK_INVALID);
    if (!flow->remaining || !b->rows) return VK_OK;
    vk_stage s = *flow->stages;
    vk_flow next = *flow;
    next.stages++;
    next.remaining--;
    size_t mark = flow->arena->used;
    rc = s.push(s.state,&next,b);
    flow->arena->used = mark;
    return rc ? stop(flow->status,rc) : atomic_load(flow->status);
}

int vk_select(vk_flow *flow, const vk_batch *b, const size_t *idx, size_t n) {
    if (!n) return VK_OK;
    if (!idx || n > VK_BATCH || vk_validate(b)) return VK_INVALID;
    for (size_t i = 0; i < n; i++) if (idx[i] >= b->rows) return VK_INVALID;
    size_t mark = flow->arena->used;
    vk_vector *cols = vk_scratch(flow->arena,b->width*sizeof(*cols));
    if (!cols) return VK_NOMEM;
    for (size_t j = 0; j < b->width; j++)
        cols[j] = vk_dictionary(n,idx,b->cols+j,NULL);
    int rc = vk_emit(flow,&(vk_batch){n,b->width,cols});
    flow->arena->used = mark;
    return rc;
}

typedef struct {
    vk_memory *memory;
    const vk_batch *source;
    const vk_stage *stages;
    size_t count;
    atomic_int *status;
} run;

static void produce(void *context, unsigned worker_id, size_t off, size_t n) {
    run *r = context;
    vk_arena *a = vk_worker_arena(r->memory,worker_id);
    size_t width = r->source->width;
    vk_reset(a);
    vk_vector *cols = vk_scratch(a,width*sizeof(*cols));
    if (!cols) { stop(r->status,VK_NOMEM); return; }
    for (size_t j = 0; j < width; j++) {
        cols[j] = r->source->cols[j];
        cols[j].offset += off;
        cols[j].rows = n;
    }
    vk_flow flow = {a,worker_id,r->status,r->stages,r->count};
    vk_emit(&flow,&(vk_batch){n,width,cols});
    vk_reset(a);
}

int vk_execute(vk_pool *p, vk_memory *m, const vk_batch *src, const vk_stage *stages,
               size_t count, atomic_int *status) {
    if (!p || !m || m->workers < vk_threads(p) || !stages || !count || vk_validate(src))
        return VK_INVALID;
    for (size_t i = 0; i < count; i++) if (!stages[i].push) return VK_INVALID;
    atomic_int local = VK_OK;
    run r = {m,src,stages,count,status ? status : &local};
    int rc = vk_scan_until(p,src->rows,produce,&r,r.status);
    return rc ? rc : atomic_load(r.status);
}
