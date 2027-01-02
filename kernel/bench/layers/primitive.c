#ifdef RAY
#include "ops/expr.c"
#else
#include "../../operators.c"
#endif
#include "../common.h"
void primitive(double *a,double *b,double *out,int64_t *idx,int len,int reps,int gather) {
#ifdef RAY
    ray_t *x=ray_vec_from_raw(RAY_F64,a,len);
    ray_t *z=ray_vec_new(RAY_F64,len);
    gather_ctx_t ctx={idx,x,z,8,false};
    int bad=0;
#else
    vk_memory *mem=vk_memory_create(1,1<<20,128<<10);
    vk_arena *arena=vk_worker_arena(mem,0);
    vk_vector x=vk_flat(VK_F64,len,a,NULL), d=vk_dictionary(len,(size_t*)idx,&x,NULL),flat;
#endif
    for(int r=0;r<reps;r++) {
#ifdef RAY
        if(gather) gather_fn(&ctx,0,0,len);
        else expr_exec_binary(OP_MUL,0,0,0,&bad,RAY_F64,out,RAY_F64,a,RAY_F64,b,len);
        BARRIER(z);
#else
        if(gather) {
            vk_reset(arena);
            CHECK(!vk_materialize(arena,&d,&flat));
            BARRIER(flat.data);
        } else {
            #pragma omp simd
            for(int i=0;i<len;i++) out[i]=product(a[i],b[i]);
        }
#endif
        BARRIER(out);
    }
#ifdef RAY
    CHECK(!bad);
    if(gather) memcpy(out,ray_data(z),8*len);
    ray_release(z); ray_release(x);
#else
    if(gather) memcpy(out,flat.data,8*len);
    vk_memory_destroy(mem);
#endif
}
