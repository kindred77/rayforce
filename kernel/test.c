#include "vk.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>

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
        vk_destroy(p);
    }
    puts("kernel tests passed");
}
