// SPDX-License-Identifier: MIT
#include "vk.h"
#include <assert.h>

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
}
