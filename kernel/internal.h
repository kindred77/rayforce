// SPDX-License-Identifier: MIT
#pragma once
#include "vk.h"

struct vk_arena {
    _Alignas(64) unsigned char *data;
    size_t capacity, used;
};

struct vk_memory {
    atomic_size_t used, peak;
    size_t limit;
    unsigned workers;
    vk_arena arenas[];
};

void *vk_alloc(vk_memory *, size_t count, size_t unit);
void vk_free(vk_memory *, void *);
int vk_scan_until(vk_pool *, size_t, vk_sink, void *, atomic_int *);
int vk_validate(const vk_batch *);
