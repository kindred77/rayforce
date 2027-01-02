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

static int verify_groups(void *arg, vk_flow *next, const vk_batch *b) {
    (void)next;
    unsigned *flags = arg;
    assert(b->width==5);
    for (size_t i=0; i<b->rows; i++) {
        vk_cell c[5];
        bool ok[5];
        for (int j=0; j<5; j++) assert(!vk_read(b->cols+j,i,c+j,ok+j));
        assert(ok[1] && ok[3] && ok[4]);
        if (!ok[0]) {
            assert(!ok[2] && c[3].i==0 && c[4].i==1);
            *flags |= 1;
        } else if (c[1].i==10) {
            assert(c[0].i==INT64_MIN && ok[2] && c[2].f==0 && c[3].i==2 && c[4].i==2);
            *flags |= 2;
        } else {
            assert(c[0].i==INT64_MIN && c[1].i==20 && ok[2] && c[2].f==8 && c[4].i==1);
            *flags |= 4;
        }
    }
    return VK_OK;
}

static int verify_join(void *arg, vk_flow *next, const vk_batch *b) {
    (void)next;
    unsigned *counts = arg;
    assert(b->width==6 && b->rows<=VK_BATCH);
    for (size_t i=0; i<b->rows; i++) {
        vk_cell c[6];
        bool ok;
        for (int j=0; j<6; j++) assert(!vk_read(b->cols+j,i,c+j,&ok) && ok);
        assert(c[0].i==c[3].i && c[1].i==c[4].i);
        int col = c[5].f==2 ? 0 : c[5].f==-2 ? 1 : 2;
        assert(col<2 && c[2].i>=0 && c[2].i<1200);
        counts[2*c[2].i+col]++;
    }
    return VK_OK;
}

static void hashes(void) {
    vk_pool *p = vk_create(4);
    vk_memory *m = vk_memory_create(4,1<<20,65536);
    assert(p && m);
    size_t base = vk_reserved(m);
    uint64_t mask = 7;
    int64_t id = INT64_MIN, bucket[] = {10,10,20,10};
    double values[] = {2,-2,8,7};
    vk_vector cols[] = {vk_constant(VK_I64,4,&id,&mask),vk_flat(VK_I64,4,bucket,NULL),
                        vk_flat(VK_F64,4,values,&mask)};
    vk_batch b = {4,3,cols};
    vk_keys keys = {2,{0,1}};
    vk_groups *g;
    assert(!vk_groups_create(m,keys,2,&g));
    assert(!vk_execute(p,m,&b,&(vk_stage){vk_groups_push,g},1,NULL));
    unsigned flags = 0;
    vk_stage check = {verify_groups,&flags};
    assert(!vk_groups_finish(g,&check,1,NULL) && flags==7);
    assert(vk_groups_finish(g,&check,1,NULL)==VK_INVALID);
    vk_groups_destroy(g);
    assert(vk_reserved(m)==base);
    vk_join *j;
    assert(!vk_join_create(m,&b,keys,keys,&j));
    int64_t seq[1200];
    for (int i=0; i<1200; i++) seq[i]=i;
    vk_vector probe[] = {vk_constant(VK_I64,1200,&id,NULL),vk_constant(VK_I64,1200,bucket,NULL),
                         vk_flat(VK_I64,1200,seq,NULL)};
    unsigned counts[2400] = {0};
    vk_stage chain[] = {{vk_join_push,j},{verify_join,counts}};
    vk_batch left = {1200,3,probe};
    assert(!vk_execute(p,m,&left,chain,2,NULL));
    for (int i=0; i<2400; i++) assert(counts[i]==1);
    atomic_int calls = 0;
    chain[1] = (vk_stage){interrupt,&calls};
    assert(vk_execute(p,m,&left,chain,2,NULL)==VK_STOP && calls==1);
    vk_join_destroy(j);
    assert(vk_reserved(m)==base && vk_peak(m)>base && vk_peak(m)<=(1<<20));
    vk_memory_destroy(m);
    m = vk_memory_create(1,2048,256);
    assert(m);
    base = vk_reserved(m);
    assert(vk_join_create(m,&left,keys,keys,&j)==VK_NOMEM && vk_reserved(m)==base);
    vk_memory_destroy(m);
    vk_destroy(p);
}

static int check_tuple(void *ctx, vk_flow *next, const vk_batch *b) {
    (void)next;
    unsigned *found = ctx;
    assert(b->width == 7);
    for (size_t i = 0; i < b->rows; i++) {
        bool valid;
        vk_cell c;
        assert(!vk_read(&b->cols[3],i,&c,&valid));
        unsigned index = valid ? (unsigned)c.i : 2;
        assert(index <= 2 && !(*found & (1u << index)));
        *found |= 1u << index;
        assert(!vk_read(&b->cols[4],i,&c,&valid) && valid && c.f==index+1);
    }
    return VK_OK;
}

static void growth_and_nulls(void) {
    vk_pool *p = vk_create(1);
    vk_memory *m = vk_memory_create(1,4096,1024);
    assert(p && m);
    size_t base = vk_reserved(m);
    int64_t ids[100];
    double values[100];
    for (int i=0; i<100; i++) { ids[i]=i; values[i]=i+1; }
    vk_vector cols[] = {vk_flat(VK_I64,100,ids,NULL),vk_flat(VK_F64,100,values,NULL)};
    vk_groups *g;
    assert(!vk_groups_create(m,(vk_keys){1,{0}},1,&g));
    vk_stage stage = {vk_groups_push,g};
    assert(vk_execute(p,m,&(vk_batch){100,2,cols},&stage,1,NULL)==VK_NOMEM);
    vk_groups_destroy(g);
    assert(vk_reserved(m)==base && vk_peak(m)<=4096);

    uint64_t mask=3;
    vk_vector v = vk_constant(VK_I64,3,ids,NULL);
    vk_vector four[] = {v,v,v,vk_flat(VK_I64,3,ids,&mask),vk_flat(VK_F64,3,values,NULL)};
    assert(!vk_groups_create(m,(vk_keys){4,{0,1,2,3}},4,&g));
    stage.state=g;
    assert(!vk_execute(p,m,&(vk_batch){3,5,four},&stage,1,NULL));
    unsigned found=0;
    assert(!vk_groups_finish(g,&(vk_stage){check_tuple,&found},1,NULL) && found==7);
    vk_groups_destroy(g);
    assert(vk_reserved(m)==base);
    vk_memory_destroy(m);
    vk_destroy(p);
}
int main(void) {
    vectors();
    pipelines();
    hashes();
    growth_and_nulls();
}
