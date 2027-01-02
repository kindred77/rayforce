// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include "../vk.h"
#include "workload.h"

static result_row output[DOMAIN];
static size_t result_count;

static int predicate(void *state, vk_flow *next, const vk_batch *b) {
    (void)state;
    size_t *idx=vk_scratch(next->arena,b->rows*sizeof(size_t));
    if (!idx) return VK_NOMEM;
    size_t n=0;
    for (size_t i=0;i<b->rows;i++) {
        bool valid;
        vk_cell c;
        if (vk_read(&b->cols[2],i,&c,&valid)) return VK_INVALID;
        if (valid && c.f>=500) idx[n++]=i;
    }
    return vk_select(next,b,idx,n);
}

static int revenue(void *state, vk_flow *next, const vk_batch *b) {
    (void)state;
    double *data=vk_scratch(next->arena,b->rows*sizeof(double));
    size_t bytes=((b->rows+63)/64)*8;
    uint64_t *bits=vk_scratch(next->arena,bytes);
    if (!data || !bits) return VK_NOMEM;
    memset(bits,0,bytes);
    for (size_t i=0;i<b->rows;i++) {
        bool a,both;
        vk_cell p,w;
        if (vk_read(&b->cols[2],i,&p,&a) || vk_read(&b->cols[6],i,&w,&both)) return VK_INVALID;
        if (a && both) {
            bits[i/64] |= UINT64_C(1) << (i%64);
            data[i]=p.f*w.f;
        }
    }
    vk_vector cols[]={b->cols[0],b->cols[5],vk_flat(VK_F64,b->rows,data,bits)};
    return vk_emit(next,&(vk_batch){b->rows,3,cols});
}

static int save(void *state, vk_flow *next, const vk_batch *b) {
    (void)state; (void)next;
    for (size_t i=0; i<b->rows; i++) {
        vk_cell c[5];
        bool ok[5];
        for (int j=0;j<5;j++) REQUIRE(!vk_read(b->cols+j,i,c+j,ok+j));
        REQUIRE(ok[0] && ok[1] && ok[3] && ok[4] && ok[2]==(c[3].i!=0));
        REQUIRE(result_count<DOMAIN);
        output[result_count++]=(result_row){c[0].i,c[1].i,c[4].i,c[3].i,ok[2]?c[2].f:0};
    }
    return VK_OK;
}

int main(int argc, char **argv) {
    generate_data(argc,argv);
    vk_pool *pool=vk_create(workers);
    vk_memory *mem=vk_memory_create(workers,128u<<20,256u<<10);
    REQUIRE(mem && pool);
    size_t base=vk_reserved(mem);
    vk_vector facts[]={vk_flat(VK_I64,rows,shard,NULL),vk_flat(VK_I64,rows,item,NULL),
                       vk_flat(VK_F64,rows,price,mask)};
    vk_vector dim[]={vk_flat(VK_I64,dim_rows,dx,NULL),vk_flat(VK_I64,dim_rows,dy,NULL),
                     vk_flat(VK_I64,dim_rows,category,NULL),vk_flat(VK_F64,dim_rows,weights,NULL)};
    vk_batch input={rows,3,facts}, build={dim_rows,4,dim};
    vk_keys keys={2,{0,1}};
    for (int r=-1; r<3; r++) {
        uint64_t start=nanos();
        vk_join *join=NULL;
        vk_groups *g=NULL;
        result_count=0;
        REQUIRE(!vk_groups_create(mem,keys,2,&g));
        vk_stage stages[4];
        size_t count=0;
        if (mode==FILTERED) stages[count++]=(vk_stage){predicate,NULL};
        if (mode!=SPARSE) {
            REQUIRE(!vk_join_create(mem,&build,keys,keys,&join));
            stages[count++]=(vk_stage){vk_join_push,join};
            stages[count++]=(vk_stage){revenue,NULL};
        }
        stages[count++]=(vk_stage){vk_groups_push,g};
        REQUIRE(!vk_execute(pool,mem,&input,stages,count,NULL));
        REQUIRE(!vk_groups_finish(g,&(vk_stage){save,NULL},1,NULL));
        vk_join_destroy(join);
        vk_groups_destroy(g);
        uint64_t dt=nanos()-start;
        REQUIRE(result_count==groups && vk_reserved(mem)==base);
        memset(seen,0,sizeof(seen));
        for (size_t i=0;i<result_count;i++) {
            result_row v=output[i];
            check_row(v.x,v.y,v.sum,v.valid!=0,v.valid,v.rows);
        }
        if (r>=0) record(dt,vk_peak(mem));
    }
    vk_memory_destroy(mem);
    vk_destroy(pool);
    release_data();
}
