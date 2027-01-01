#include "vk.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>

// Scalar differential checks across irregular batch and ticket boundaries.
// All arithmetic is exactly representable, including negative/cancelling groups.
static void differential(vk_pool *p) {
    enum { K = 257, M = 5 * VK_GRAIN + 131 };
    static int64_t keys[M], dim[K], ids[K];
    static double a[M], b[M], weights[K], out[K];
    uint32_t seed = 56117;
    for (int i = 0; i < K; i++) {
        dim[i] = K-1-i;
        weights[i] = (int)dim[i] - 99;
    }
    for (int pass = 0; pass < 5; pass++) {
        size_t rows = M - pass * 173;
        double sums[K] = {0}, expected_dot = 0, expected_filter = 0, expected_join = 0;
        int present[K] = {0};
        for (size_t i = 0; i < rows; i++) {
            seed = seed * 1664525u + 1013904223u;
            int j = seed % K;
            if (pass == 1 && (seed & 15)) j = 123;
            if (pass == 2) j = 3;
            keys[i] = j;
            a[i] = pass == 3 ? 0 : (int)(seed % 17) - 8;
            b[i] = (int)(i % 13) - 6;
            sums[j] += a[i];
            present[j] = 1;
            expected_dot += a[i]*b[i];
            if (j >= 5 && j < 150 && b[i] >= -4 && b[i] < 2) expected_filter += a[i]*b[i];
            if (j > 0) expected_join += j - 99;
        }
        double sum;
        vk_filter f = {keys,b,5,150,-4,2};
        assert(!vk_dot(p,rows,a,b,NULL,&sum) && sum == expected_dot);
        assert(!vk_dot(p,rows,a,b,&f,&sum) && sum == expected_filter);
        assert(!vk_join_sum(p,rows,keys,K-1,dim,weights,K,&sum) && sum == expected_join);
        size_t count, at = 0;
        assert(!vk_group_sum(p,rows,keys,a,K,ids,out,&count));
        for (int i = 0; i < K; i++) if (present[i]) {
            assert(at < count && ids[at] == i && out[at] == sums[i]);
            at++;
        }
        assert(at == count);
        keys[rows-1] = -1;
        assert(vk_group_sum(p,rows,keys,a,K,ids,out,&count) < 0);
    }
}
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
        differential(p);
        vk_destroy(p);
    }
    puts("kernel tests passed");
}
