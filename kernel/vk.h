// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { VK_BATCH = 1024, VK_GRAIN = 32 * VK_BATCH, VK_MAX_THREADS = 64 };
typedef struct vk_pool vk_pool;

// The caller participates as worker zero. Single driver, no nested scans.
// Sink owns per-worker state. The slice [offset, offset+count) is borrowed.
typedef void (*vk_sink)(void *context, unsigned worker, size_t offset, size_t count);
vk_pool *vk_create(unsigned threads);
void vk_destroy(vk_pool *pool);
unsigned vk_threads(const vk_pool *pool);
int vk_scan(vk_pool *pool, size_t rows, vk_sink push, void *context);
