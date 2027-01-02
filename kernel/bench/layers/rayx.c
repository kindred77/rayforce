#define _GNU_SOURCE
#include "rayforce.h"
#include "ops/ops.h"
#include "core/pool.h"
#include "../workload.h"

static ray_t *checked(ray_t *t) {
    if (!t || RAY_IS_ERR(t)) {
        fprintf(stderr,"Rayforce: %s\n",t?ray_err_msg(t):"null");
        exit(2);
    }
    return t;
}
static ray_t *column(ray_t *t,const char *name,int type,void *ptr,size_t n) {
    ray_t *v=checked(ray_vec_from_raw(type,ptr,n));
    if(ptr==price) for(size_t i=0;i<n;i+=32) ray_vec_set_null(v,i,true);
    t=checked(ray_table_add_col(t,ray_sym_intern(name,strlen(name)),v));
    ray_release(v);
    return t;
}
static void verify(ray_t *t) {
    ray_t *v[5];
    for(int j=0;j<5;j++) {
        v[j]=checked(ray_table_get_col_idx(t,j));
        REQUIRE(v[j]->type==(j==2?RAY_F64:RAY_I64));
        REQUIRE(v[j]->len==(int64_t)groups);
    }
    memset(seen,0,sizeof(seen));
    for(size_t i=0;i<groups;i++) {
        #define AT(j) ((int64_t*)ray_data(v[j]))[i]
        check_row(AT(0),AT(1),((double*)ray_data(v[2]))[i],!ray_vec_is_null(v[2],i),AT(3),AT(4));
    }
}
int main(int argc,char **argv) {
    generate_data(argc,argv);
    ray_heap_init();
    REQUIRE(ray_sym_init()==RAY_OK && ray_pool_init_total(workers)==RAY_OK);
    ray_t *t=column(ray_table_new(3),"x",RAY_I64,shard,rows);
    t=column(t,"y",RAY_I64,item,rows);
    t=column(t,"p",RAY_F64,price,rows);
    ray_graph_t *j=ray_graph_new(t), *g=NULL;
    ray_op_t *join=NULL,*group=NULL;
    if(mode!=SPARSE) {
        ray_t *d=column(ray_table_new(4),"x",RAY_I64,dx,dim_rows);
        d=column(d,"y",RAY_I64,dy,dim_rows);
        d=column(d,"c",RAY_I64,category,dim_rows);
        d=column(d,"w",RAY_F64,weights,dim_rows);
        ray_op_t *keys[]={ray_scan(j,"x"),ray_scan(j,"y")};
        ray_op_t *left=ray_const_table(j,t);
        if(mode==FILTERED)
            left=ray_filter(j,left,ray_ge(j,ray_scan(j,"p"),ray_const_f64(j,500)));
        join=ray_join(j,left,keys,ray_const_table(j,d),keys,2,0);
        join=ray_optimize(j,join);
        REQUIRE(join);
        ray_release(d);
    }
    for(int r=-1;r<3;r++) {
        uint64_t start=nanos();
        ray_t *src=join?checked(ray_execute(j,join)):t;
        if(!g) {
            g=ray_graph_new(src);
            ray_op_t *keys[]={ray_scan(g,"x"),ray_scan(g,join?"c":"y")};
            ray_op_t *val=ray_scan(g,"p");
            if(join) val=ray_mul(g,val,ray_scan(g,"w"));
            ray_op_t *ins[]={val,val,keys[0]};
            uint16_t ops[]={OP_SUM,OP_COUNT_NN,OP_COUNT};
            group=ray_optimize(g,ray_group(g,keys,2,ops,ins,3));
            REQUIRE(group);
        }
        g->table=src;
        ray_t *result=checked(ray_execute(g,group));
        g->table=NULL;
        if(join) ray_release(src);
        // Rayforce SUM of a group containing only NULLs can be zero.
        // Convert it to SQL NULL using the computed non-null count.
        ray_t *sum=checked(ray_table_get_col_idx(result,2));
        ray_t *cnt=checked(ray_table_get_col_idx(result,3));
        REQUIRE(cnt->type==RAY_I64 && cnt->len==sum->len);
        for(int64_t i=0;i<cnt->len;i++)
            if(!((int64_t*)ray_data(cnt))[i]) ray_vec_set_null(sum,i,true);
        uint64_t dt=nanos()-start;
        verify(result);
        ray_release(result);
        if(r<0) ray_release(src); // drop graph_new's retained reference
        if(r>=0) record(dt,0);
    }
    ray_graph_free(g);
    ray_graph_free(j);
    ray_release(t);
    ray_pool_destroy();
    ray_sym_destroy();
    ray_heap_destroy();
    release_data();
}
