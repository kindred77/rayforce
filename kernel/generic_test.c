// SPDX-License-Identifier: MIT
#include "vk.h"
#include <assert.h>
static int pick(void *state, vk_flow *next, const vk_batch *b) {
    (void)state;
    size_t idx[VK_BATCH], n = 0;
    for (size_t i = 0; i < b->rows; i++) {
        vk_cell c;
        bool ok;
        assert(!vk_read(b->cols,i,&c,&ok));
        if (ok && c.i%2) idx[n++] = i;
    }
    for (int i = 0; i < 3; i++) {
        int rc = vk_select(next,b,idx,n);
        if (rc) return rc;
    }
    return VK_OK;
}

static int collect(void *state, vk_flow *next, const vk_batch *b) {
    int64_t *sums = state;
    for (size_t i = 0; i < b->rows; i++) {
        vk_cell c;
        bool ok;
        assert(!vk_read(b->cols,i,&c,&ok) && ok);
        sums[next->worker] += c.i;
    }
    return vk_emit(next,b);
}

static int interrupt(void *state, vk_flow *next, const vk_batch *b) {
    (void)next; (void)b;
    atomic_fetch_add((atomic_int *)state,1);
    return VK_STOP;
}

static void pipelines(void) {
    enum { N = VK_GRAIN*6+83 };
    static int64_t values[N];
    static uint64_t valid[(N+63)/64];
    int64_t reference = 0, sums[4] = {0};
    for (size_t i = 0; i < N; i++) {
        values[i] = i;
        if (i%7) valid[i/64] |= UINT64_C(1) << (i%64);
        if (i%7 && i%2) reference += i;
    }
    vk_pool *p = vk_create(4);
    vk_memory *m = vk_memory_create(4,4096,128);
    vk_vector col = vk_flat(VK_I64,N,values,valid);
    vk_batch b = {N,1,&col};
    atomic_int calls = 0, status = VK_STOP;
    vk_stage stages[] = {{pick,NULL},{collect,sums},{interrupt,&calls}};
    assert(vk_execute(p,m,&b,stages,3,&status)==VK_STOP && calls==0);
    status = VK_OK;
    assert(vk_execute(p,m,&b,stages,3,&status)==VK_STOP && calls>0 && calls<=4);
    for (int i = 0; i < 4; i++) sums[i] = 0;
    assert(!vk_execute(p,m,&b,stages,2,NULL));
    assert(sums[0]+sums[1]+sums[2]+sums[3]==3*reference);
    vk_memory_destroy(m);
    m = vk_memory_create(4,4096,64);
    assert(vk_execute(p,m,&b,stages,2,NULL)==VK_NOMEM);
    vk_memory_destroy(m);
    vk_destroy(p);
}

static void vectors(void) {
    assert(!vk_memory_create(4,1024,1024));
    vk_memory *m = vk_memory_create(2,8192,2048);
    assert(m && vk_peak(m) == vk_reserved(m));
    vk_arena *a = vk_worker_arena(m,0);
    assert(a && !vk_worker_arena(m,2) && !vk_scratch(a,SIZE_MAX));
    int64_t data[] = {3,5,9};
    uint64_t base = 5, mask = 7;
    size_t ix[] = {2,1,0,999}, rev[] = {3,2,1,0};
    vk_vector f = vk_flat(VK_I64,3,data,&base);
    vk_vector d = vk_dictionary(4,ix,&f,&mask);
    vk_vector r = vk_dictionary(4,rev,&d,NULL), out;
    assert(!vk_materialize(a,&r,&out));
    assert(out.valid[0] == 10 && ((int64_t *)out.data)[1]==3 && ((int64_t *)out.data)[3]==9);
    assert(!vk_scratch(a,2048));
    vk_reset(a);
    vk_vector c = vk_constant(VK_I64,70,data,NULL);
    vk_vector tmp;
    assert(!vk_materialize(a,&c,&tmp) && !tmp.valid && tmp.data == out.data);
    assert(((int64_t *)tmp.data)[69]==3);
    mask = 15;
    assert(vk_materialize(a,&r,&out)==VK_INVALID);
    vk_memory_destroy(m);
}

int main(void) {
    vectors();
    pipelines();
}
