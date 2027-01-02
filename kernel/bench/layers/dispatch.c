#define _GNU_SOURCE
#include "dispatch.h"
#include "rayforce.h"
#include "core/pool.h"
#include "../../vk.h"
#include <stdlib.h>
static vk_pool *vk;
_Static_assert(VK_BATCH==UNIT && VK_GRAIN==TASK_ROWS,"unequal geometry");
static void push(void *p,unsigned w,size_t s,size_t n) { consume(s,s+n); }
static void morsel(void *p,uint32_t w,int64_t s,int64_t e) {
    for(int i=s;i<e;i+=UNIT) consume(i,i+UNIT<e?i+UNIT:e);
}
void start_pools(void) {
    duck_start();
    ray_heap_init();
    if(ray_sym_init()!=RAY_OK || ray_pool_init_total(NTHREAD)!=RAY_OK ||
       ray_pool_total_workers(ray_pool_get())!=NTHREAD) abort();
    vk=vk_create(NTHREAD);
    if(!vk) abort();
}
void stop_pools(void) {
    vk_destroy(vk);
    ray_pool_destroy();
    ray_sym_destroy();
    ray_heap_destroy();
    duck_stop();
}
void dispatch(int engine,int size) {
    switch(engine) {
    case 0: duck_run(size); break;
    case 1: ray_pool_dispatch_grain(ray_pool_get(),morsel,NULL,size,TASK_ROWS); break;
    case 2: if(vk_scan(vk,size,push,NULL)) abort(); break;
    default: abort();
    }
}
