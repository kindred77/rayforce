// SPDX-License-Identifier: MIT
// Range claiming and half-range stealing adapted from src/core/pool.c.
// Copyright (c) 2025-2026 Anton Kundenko
#include "internal.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdlib.h>

typedef struct {
    _Alignas(64) _Atomic uint64_t range;
    pthread_t thread;
    vk_pool *pool;
    unsigned id;
} slot;

struct vk_pool {
    pthread_mutex_t mutex;
    pthread_cond_t ready, done;
    unsigned size, running;
    uint64_t generation;
    bool stop;
    atomic_int *status;
    size_t rows;
    vk_sink push;
    void *context;
    slot workers[];
};

#define RANGE_HEAD(x) ((uint32_t)((x) >> 32))
#define RANGE_TAIL(x) ((uint32_t)(x))
#define RANGE_PACK(h,t) (((uint64_t)(h) << 32) | (uint32_t)(t))

static bool take(slot *s, uint32_t *out) {
    uint64_t cur = atomic_load_explicit(&s->range, memory_order_acquire);
    for (;;) {
        uint32_t h = RANGE_HEAD(cur), t = RANGE_TAIL(cur);
        if (h == t) return false;
        if (atomic_compare_exchange_weak_explicit(&s->range, &cur, RANGE_PACK(h + 1, t),
                memory_order_acq_rel, memory_order_acquire)) {
            *out = h;
            return true;
        }
    }
}

static bool steal(vk_pool *p, unsigned id) {
    for (unsigned k = 1; k < p->size; k++) {
        slot *v = &p->workers[(id + k) % p->size];
        uint64_t cur = atomic_load_explicit(&v->range, memory_order_acquire);
        for (;;) {
            uint32_t h = RANGE_HEAD(cur), t = RANGE_TAIL(cur);
            if (h == t) break;
            uint32_t cut = h + (t - h) / 2;
            if (atomic_compare_exchange_weak_explicit(&v->range, &cur, RANGE_PACK(h, cut),
                    memory_order_acq_rel, memory_order_acquire)) {
                atomic_store_explicit(&p->workers[id].range, RANGE_PACK(cut, t), memory_order_release);
                return true;
            }
        }
    }
    return false;
}

static void drain(slot *s) {
    vk_pool *p = s->pool;
    do {
        uint32_t ticket;
        while (take(s, &ticket)) {
            size_t start = (size_t)ticket * VK_GRAIN;
            size_t len = p->rows - start;
            if (len > VK_GRAIN) len = VK_GRAIN;
            for (size_t i = 0; i < len; i += VK_BATCH) {
                if (p->status && atomic_load(p->status)) return;
                p->push(p->context, s->id, start+i, len-i < VK_BATCH ? len-i : VK_BATCH);
            }
        }
    } while (steal(p, s->id));
}

static void *worker(void *arg) {
    slot *s = arg;
    vk_pool *p = s->pool;
    uint64_t seen = 0;
    pthread_mutex_lock(&p->mutex);
    for (;;) {
        while (!p->stop && seen == p->generation)
            pthread_cond_wait(&p->ready, &p->mutex);
        if (p->stop) break;
        seen = p->generation;
        pthread_mutex_unlock(&p->mutex);
        drain(s);
        pthread_mutex_lock(&p->mutex);
        if (--p->running == 0) pthread_cond_signal(&p->done);
    }
    pthread_mutex_unlock(&p->mutex);
    return NULL;
}

void vk_destroy(vk_pool *p) {
    if (!p) return;
    pthread_mutex_lock(&p->mutex);
    p->stop = true;
    pthread_cond_broadcast(&p->ready);
    pthread_mutex_unlock(&p->mutex);
    for (unsigned i = 1; i < p->size; i++) pthread_join(p->workers[i].thread, NULL);
    pthread_cond_destroy(&p->done);
    pthread_cond_destroy(&p->ready);
    pthread_mutex_destroy(&p->mutex);
    free(p);
}

vk_pool *vk_create(unsigned threads) {
    if (!threads || threads > VK_MAX_THREADS) return NULL;
    vk_pool *p = aligned_alloc(64, sizeof(*p) + threads * sizeof(slot));
    if (!p) return NULL;
    *p = (vk_pool){.size = threads};
    if (pthread_mutex_init(&p->mutex, NULL)) goto fail;
    if (pthread_cond_init(&p->ready, NULL)) goto mutex;
    if (pthread_cond_init(&p->done, NULL)) goto ready;
    for (unsigned i = 0; i < threads; i++) {
        slot *s = &p->workers[i];
        s->pool = p;
        s->id = i;
        atomic_init(&s->range, 0);
        if (i && pthread_create(&s->thread, NULL, worker, s)) {
            p->size = i;
            vk_destroy(p);
            return NULL;
        }
    }
    return p;
ready:
    pthread_cond_destroy(&p->ready);
mutex:
    pthread_mutex_destroy(&p->mutex);
fail:
    free(p);
    return NULL;
}

unsigned vk_threads(const vk_pool *p) { return p->size; }

int vk_scan(vk_pool *p, size_t rows, vk_sink push, void *ctx) {
    return vk_scan_until(p, rows, push, ctx, NULL);
}

int vk_scan_until(vk_pool *p, size_t rows, vk_sink push, void *ctx, atomic_int *status) {
    if (!p || !push) return -1;
    if (!rows) return 0;
    size_t tasks = 1 + (rows-1)/VK_GRAIN;
    if (tasks > UINT32_MAX) return -1;
    if (p->size == 1 || tasks == 1) {
        for (size_t i = 0; i < rows; ) {
            size_t count = rows-i < VK_BATCH ? rows-i : VK_BATCH;
            if (status && atomic_load(status)) break;
            push(ctx, 0, i, count);
            i += count;
        }
        return 0;
    }
    pthread_mutex_lock(&p->mutex);
    p->status = status;
    p->rows = rows;
    p->context = ctx;
    p->push = push;
    for (unsigned i = 0; i < p->size; i++) {
        uint32_t lo = (uint64_t)tasks * i / p->size;
        uint32_t hi = (uint64_t)tasks * (i+1) / p->size;
        atomic_store(&p->workers[i].range, RANGE_PACK(lo, hi));
    }
    p->running = p->size-1;
    p->generation++;
    pthread_cond_broadcast(&p->ready);
    pthread_mutex_unlock(&p->mutex);
    drain(p->workers);
    pthread_mutex_lock(&p->mutex);
    while (p->running) pthread_cond_wait(&p->done, &p->mutex);
    pthread_mutex_unlock(&p->mutex);
    return 0;
}
