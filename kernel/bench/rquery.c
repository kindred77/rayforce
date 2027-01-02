#define _GNU_SOURCE
#include "rayforce.h"
#include "ops/ops.h"
#include "core/pool.h"
#include "olap.h"
extern ray_t* exec_reduction(ray_graph_t*,ray_op_t*,ray_t*);
extern ray_t* exec_group(ray_graph_t*,ray_op_t*,ray_t*,int64_t);
static ray_graph_t *rg;static ray_op_t *reduce;
static ray_graph_t *g;
static ray_op_t *root;
static int64_t wid;
static ray_t* col(ray_t* t,const char*name,int type,void*p,int count){
 ray_t*v=ray_vec_from_raw(type,p,count);
 t=ray_table_add_col(t,ray_sym_intern(name,strlen(name)),v);ray_release(v);
 CHECK(t&&!RAY_IS_ERR(t));return t;
}
#ifdef DIRECT
#include "layers/sample.h"
#endif
static void run(int verify){

#ifdef DIRECT
 SAMPLE_START
#endif
#ifdef DIRECT
 ray_t *r=getenv("OPERATOR")?exec_group(g,root,g->table,0):ray_execute(g,root);
#else
 ray_t *r=ray_execute(g,root);
#endif
 if(!r||RAY_IS_ERR(r)){fprintf(stderr,"exec error %s\n",r?ray_err_msg(r):"null");exit(2);}
 if(query==JOIN){
  ray_t* w=ray_table_get_col(r,wid);CHECK(w&&w->len==n);
  ray_t* total=exec_reduction(rg,reduce,w);ray_release(r);r=total;
 }

#ifdef DIRECT
 SAMPLE_END
#endif
 if(verify){
  reset_check();
  if(query==GROUP){
   ray_t *ids=ray_table_get_col_idx(r,0),*vals=ray_table_get_col_idx(r,1);
   CHECK(ids&&vals&&ids->type==RAY_I64&&vals->type==RAY_F64);
   for(int j=0;j<ids->len;j++)verify_row(((int64_t*)ray_data(ids))[j],((double*)ray_data(vals))[j]);
  }else {CHECK(r->type==-RAY_F64);verify_row(0,r->f64);}
  check_end();
 }
 ray_release(r);
}
int main(int argc,char**argv){
 generate(argc,argv);
 ray_heap_init();CHECK(ray_sym_init()==RAY_OK);CHECK(ray_pool_init_total(threads)==RAY_OK);
 CHECK(ray_pool_total_workers(ray_pool_get())==threads);
 ray_t* t=ray_table_new(4),*d=NULL;
 if(query==GROUP||query==JOIN)t=col(t,"id",RAY_I64,key,n);
 if(query!=JOIN)t=col(t,"price",RAY_F64,price,n);
 if(query==FILTER||query==REDUCE)t=col(t,"disc",RAY_F64,disc,n);
 if(query==FILTER)t=col(t,"daynum",RAY_I64,day,n);
 g=ray_graph_new(t);
 if(query==GROUP){
  ray_op_t *keys[]={ray_scan(g,"id")},*ins[]={ray_scan(g,"price")};
  uint16_t ops[]={OP_SUM};root=ray_group(g,keys,1,ops,ins,1);
 }else if(query==JOIN){
  d=col(ray_table_new(2),"id",RAY_I64,dimkey,k);
  d=col(d,"wt",RAY_F64,weight,k);wid=ray_sym_intern("wt",2);
  ray_op_t *keys[]={ray_scan(g,"id")};
  rg=ray_graph_new(d);reduce=ray_sum(rg,ray_scan(rg,"wt"));
  root=ray_join(g,ray_const_table(g,t),keys,ray_const_table(g,d),keys,1,0);
 }else{
  ray_op_t *p=ray_scan(g,"price"),*v=ray_scan(g,"disc"),*amount=ray_mul(g,p,v);
  if(query==FILTER){
   ray_op_t* dt=ray_scan(g,"daynum");
   ray_op_t* dates=ray_and(g,ray_ge(g,dt,ray_const_i64(g,365)),ray_lt(g,dt,ray_const_i64(g,730)));
   ray_op_t* discounts=ray_and(g,ray_ge(g,v,ray_const_f64(g,5)),ray_lt(g,v,ray_const_f64(g,8)));
   amount=ray_filter(g,amount,ray_and(g,dates,discounts));
  }
  root=ray_sum(g,amount);
 }
 root=ray_optimize(g,root);CHECK(root);

#ifdef DIRECT
 sample(run);
#else
 measure(run);
#endif
 if(rg)ray_graph_free(rg);ray_graph_free(g);ray_release(t);if(d)ray_release(d);
 ray_pool_destroy();ray_sym_destroy();ray_heap_destroy();
}
