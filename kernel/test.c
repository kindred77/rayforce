#include "vk.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
static void operators(vk_pool *p) {
    int64_t keys[] = {2, 0, 2, 4, 4}, ids[5], dim[] = {4, 2, 0};
    double a[] = {2, 1, -2, 5, 7}, b[] = {3, 4, 2, 1, 0}, out[5], sum;
    size_t count;
    vk_filter f = {keys,b,2,4,2,3};
    assert(vk_dot(p,5,a,b,NULL,&sum)==0 && sum==11);
    assert(vk_dot(p,5,a,b,&f,&sum)==0 && sum==-4);
    assert(vk_dot(p,0,NULL,NULL,NULL,&sum)==0 && sum==0);
    assert(vk_group_sum(p,5,keys,a,5,ids,out,&count)==0 && count==3);
    assert(ids[0]==0 && ids[1]==2 && ids[2]==4 && out[0]==1 && out[1]==0 && out[2]==12);
    assert(vk_group_sum(p,5,keys,a,4,ids,out,&count)<0);
    assert(vk_join_sum(p,5,keys,3,dim,b,5,&sum)==0 && sum==16);
    keys[0]=-1;
    assert(vk_join_sum(p,5,keys,2,dim,b,5,&sum)==0 && sum==10);
    assert(vk_group_sum(p,5,keys,a,5,ids,out,&count)<0);
    dim[1]=4;
    assert(vk_join_sum(p,5,keys,2,dim,b,5,&sum)<0);
}

enum { N = 13*VK_GRAIN+17 };
static atomic_uint hits[N];
static void count(void *ctx, unsigned id, size_t off, size_t len) {
    assert(id < vk_threads(ctx) && len && len <= VK_BATCH && off+len <= N);
    for (size_t i = off; i < off+len; i++) atomic_fetch_add(hits+i, 1);
}
int main(void) {
    assert(!vk_create(0) && !vk_create(VK_MAX_THREADS+1));
    for (unsigned t = 1; t <= 4; t++) {
        vk_pool *p = vk_create(t);
        assert(p && vk_threads(p)==t);
        for (int i = 0; i < 30; i++) {
            size_t n = i%3 == 0 ? 0 : i%3 == 1 ? VK_GRAIN+1 : N;
            assert(!vk_scan(p,n,count,p));
            for (size_t j = 0; j < N; j++) assert(atomic_exchange(hits+j,0)==(j<n));
        }
        operators(p);
        vk_destroy(p);
    }
    puts("kernel tests passed");
}
