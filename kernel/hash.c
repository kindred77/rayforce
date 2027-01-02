// SPDX-License-Identifier: MIT
#include "internal.h"
#include <string.h>
#include <limits.h>

typedef struct {
    int64_t parts[VK_MAX_KEYS];
    unsigned nulls;
} key;

typedef struct {
    key k;
    uint64_t hash;
    double sum;
    int64_t count, rows;
    size_t head; // join chain, one based
} entry;

typedef struct {
    size_t capacity, used;
    entry *slots;
    unsigned char pad[40];
} table;

static uint64_t mix(uint64_t x) {
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

static bool schema(const vk_batch *b, vk_keys keys) {
    for (size_t j = 0; j < keys.count; j++)
        if (keys.col[j] >= b->width || b->cols[keys.col[j]].type != VK_I64) return false;
    return true;
}

static inline int extract(const vk_batch *b, const vk_keys *spec, size_t i, key *k, uint64_t *h) {
    *k = (key){0};
    uint64_t hash = 0;
    for (size_t j = 0; j < spec->count; j++) {
        const vk_vector *v = &b->cols[spec->col[j]];
        if (v->encoding == VK_FLAT && !v->valid) {
            k->parts[j] = ((const int64_t *)v->data)[v->offset+i];
        } else {
            bool ok;
            vk_cell c;
            if (vk_read(v,i,&c,&ok)) return VK_INVALID;
            if (ok) k->parts[j] = c.i;
            else k->nulls |= 1u << j;
        }
        hash = mix(hash + (uint64_t)k->parts[j] + UINT64_C(0x9e3779b97f4a7c15));
    }
    *h = hash ^ k->nulls;
    if (!*h) *h = 1;
    return VK_OK;
}

static entry *find_slot(table *t, const key *k, uint64_t hash) {
    size_t mask = t->capacity-1;
    size_t i = hash & mask;
    for (;;) {
        entry *e = &t->slots[i];
        if (!e->hash || (e->hash == hash && e->k.nulls == k->nulls &&
            !memcmp(e->k.parts,k->parts,sizeof(k->parts)))) return e;
        i = (i+1) & mask;
    }
}

static entry *insert(vk_memory *m, table *t, const key *k, uint64_t hash) {
    entry *e = t->capacity ? find_slot(t,k,hash) : NULL;
    if (e && e->hash) return e;
    if (!e || t->used >= t->capacity - t->capacity/4) {
        table next = {.capacity = t->capacity ? t->capacity*2 : 16, .used = t->used};
        next.slots = vk_alloc(m,next.capacity,sizeof(entry));
        if (!next.slots) return NULL;
        for (size_t i = 0; i < t->capacity; i++) {
            entry *old = t->slots+i;
            if (old->hash) *find_slot(&next,&old->k,old->hash) = *old;
        }
        vk_free(m,t->slots);
        *t = next;
        e = find_slot(t,k,hash);
    }
    e->k = *k;
    e->hash = hash;
    t->used++;
    return e;
}

struct vk_groups {
    vk_memory *memory;
    vk_keys keys;
    size_t value;
    bool sealed;
    table workers[];
};

int vk_groups_create(vk_memory *m, vk_keys keys, size_t value, vk_groups **out) {
    if (!m || !out || !keys.count || keys.count > VK_MAX_KEYS) return VK_INVALID;
    vk_groups *g = vk_alloc(m,1,sizeof(*g)+m->workers*sizeof(table));
    if (!g) return VK_NOMEM;
    g->memory = m;
    g->keys = keys;
    g->value = value;
    *out = g;
    return VK_OK;
}

void vk_groups_destroy(vk_groups *g) {
    if (!g) return;
    for (unsigned w = 0; w < g->memory->workers; w++) vk_free(g->memory,g->workers[w].slots);
    vk_free(g->memory,g);
}

int vk_groups_push(void *ctx, vk_flow *next, const vk_batch *b) {
    vk_groups *g = ctx;
    if (!g || g->sealed || next->worker >= g->memory->workers ||
        !schema(b,g->keys) || g->value >= b->width || b->cols[g->value].type != VK_F64)
        return VK_INVALID;
    table *t = &g->workers[next->worker];
    const vk_vector *v = b->cols+g->value;
    for (size_t i = 0; i < b->rows; i++) {
        key k;
        uint64_t hash;
        if (extract(b,&g->keys,i,&k,&hash)) return VK_INVALID;
        entry *e = insert(g->memory,t,&k,hash);
        if (!e) return VK_NOMEM;
        if (e->rows == INT64_MAX) return VK_INVALID;
        e->rows++;
        if (v->encoding == VK_FLAT && !v->valid) {
            e->sum += ((const double *)v->data)[v->offset+i];
        } else {
            vk_cell c;
            bool ok;
            if (vk_read(v,i,&c,&ok)) return VK_INVALID;
            if (!ok) continue;
            e->sum += c.f;
        }
        e->count++;
    }
    return VK_OK;
}

static int merge(vk_groups *g, atomic_int *status) {
    for (unsigned w = 1; w < g->memory->workers; w++) {
        table *t = g->workers+w;
        for (size_t i = 0; i < t->capacity; i++) {
            if (i%VK_BATCH == 0 && atomic_load(status)) return atomic_load(status);
            entry *src = t->slots+i;
            if (!src->hash) continue;
            entry *dst = insert(g->memory,g->workers,&src->k,src->hash);
            if (!dst) return VK_NOMEM;
            if (dst->rows > INT64_MAX-src->rows) return VK_INVALID;
            dst->sum += src->sum;
            dst->count += src->count;
            dst->rows += src->rows;
        }
        vk_free(g->memory,t->slots);
        t->slots = NULL;
    }
    return VK_OK;
}

static int output(vk_groups *g, vk_flow *flow) {
    table *t = g->workers;
    size_t nk = g->keys.count, width = nk+3;
    vk_vector cols[VK_MAX_KEYS+3];
    size_t cap = t->used < VK_BATCH ? t->used : VK_BATCH;
    if (!cap) return VK_OK;
    size_t words = (cap+63)/64;
    uint64_t *valid = vk_scratch(flow->arena,(nk+1)*words*sizeof(uint64_t));
    if (!valid) return VK_NOMEM;
    void *data[VK_MAX_KEYS+3];
    for (size_t j = 0; j < width; j++) {
        data[j] = vk_scratch(flow->arena,cap*sizeof(vk_cell));
        if (!data[j]) return VK_NOMEM;
        cols[j] = vk_flat(j == nk ? VK_F64 : VK_I64,0,data[j],j <= nk ? valid+j*words : NULL);
    }
    size_t n = 0, left = t->used;
    for (size_t i = 0; i < t->capacity; i++) {
        entry *e = t->slots+i;
        if (!e->hash) continue;
        if (!n) memset(valid,0,(nk+1)*words*sizeof(uint64_t));
        for (size_t j = 0; j < nk; j++) {
            ((int64_t *)data[j])[n] = e->k.parts[j];
            if (!(e->k.nulls & (1u<<j))) valid[j*words+n/64] |= UINT64_C(1) << (n%64);
        }
        if (e->count) valid[nk*words+n/64] |= UINT64_C(1) << (n%64);
        ((double *)data[nk])[n] = e->sum;
        ((int64_t *)data[nk+1])[n] = e->count;
        ((int64_t *)data[nk+2])[n] = e->rows;
        left--;
        if (++n == cap || !left) {
            for (size_t j = 0; j < width; j++) cols[j].rows = n;
            int rc = vk_emit(flow,&(vk_batch){n,width,cols});
            if (rc) return rc;
            n = 0;
        }
    }
    return VK_OK;
}

int vk_groups_finish(vk_groups *g, const vk_stage *stages, size_t n, atomic_int *status) {
    if (!g || g->sealed || !n || !stages) return VK_INVALID;
    for (size_t i = 0; i < n; i++) if (!stages[i].push) return VK_INVALID;
    g->sealed = true;
    atomic_int local = VK_OK;
    if (!status) status = &local;
    if (atomic_load(status)) return atomic_load(status);
    vk_flow flow = {g->memory->arenas,0,status,stages,n};
    vk_reset(flow.arena);
    int rc = merge(g,status);
    if (!rc) rc = output(g,&flow);
    vk_reset(flow.arena);
    return rc;
}

struct vk_join {
    vk_memory *memory;
    vk_batch build;
    vk_keys probe;
    table index;
    size_t *links;
};

void vk_join_destroy(vk_join *j) {
    if (!j) return;
    vk_free(j->memory,j->links);
    vk_free(j->memory,j->index.slots);
    vk_free(j->memory,j);
}

int vk_join_create(vk_memory *m, const vk_batch *build, vk_keys keys, vk_keys probe, vk_join **out) {
    if (!m || !out || vk_validate(build) || !keys.count || keys.count > VK_MAX_KEYS ||
        keys.count != probe.count || !schema(build,keys)) return VK_INVALID;
    vk_join *j = vk_alloc(m,1,sizeof(*j));
    if (!j) return VK_NOMEM;
    j->memory = m;
    j->build = *build;
    j->probe = probe;
    j->links = vk_alloc(m,build->rows,sizeof(size_t));
    if (!j->links && build->rows) goto oom;
    for (size_t i = 0; i < build->rows; i++) {
        key k;
        uint64_t hash;
        if (extract(build,&keys,i,&k,&hash)) { vk_join_destroy(j); return VK_INVALID; }
        if (k.nulls) continue;
        entry *e = insert(m,&j->index,&k,hash);
        if (!e) goto oom;
        j->links[i] = e->head;
        e->head = i+1;
    }
    *out = j;
    return VK_OK;
oom:
    vk_join_destroy(j);
    return VK_NOMEM;
}

static int matched(vk_flow *next, const vk_batch *l, const vk_batch *r, vk_vector *cols,
                   size_t *left, size_t *right, size_t n) {
    for (size_t c = 0; c < l->width; c++) cols[c] = vk_dictionary(n,left,l->cols+c,NULL);
    for (size_t c = 0; c < r->width; c++) cols[l->width+c] = vk_dictionary(n,right,r->cols+c,NULL);
    return vk_emit(next,&(vk_batch){n,l->width+r->width,cols});
}

int vk_join_push(void *ctx, vk_flow *next, const vk_batch *b) {
    vk_join *j = ctx;
    if (!j || !schema(b,j->probe) || j->build.width > SIZE_MAX/sizeof(vk_vector)-b->width)
        return VK_INVALID;
    if (!j->index.used) return VK_OK;
    vk_vector *cols = vk_scratch(next->arena,(b->width+j->build.width)*sizeof(*cols));
    size_t *left = vk_scratch(next->arena,2*VK_BATCH*sizeof(size_t));
    if (!cols || !left) return VK_NOMEM;
    size_t *right = left+VK_BATCH, n = 0;
    for (size_t i = 0; i < b->rows; i++) {
        key k;
        uint64_t hash;
        if (extract(b,&j->probe,i,&k,&hash)) return VK_INVALID;
        if (k.nulls) continue;
        entry *e = find_slot(&j->index,&k,hash);
        for (size_t p = e->head; p; p = j->links[p-1]) {
            left[n] = i;
            right[n] = p-1;
            if (++n == VK_BATCH) {
                int rc = matched(next,b,&j->build,cols,left,right,n);
                if (rc) return rc;
                n = 0;
            }
        }
    }
    return n ? matched(next,b,&j->build,cols,left,right,n) : VK_OK;
}
