// Same machine code, input addresses, allocator, batch size and merge for
// all three engines. The only substitution is the pool running consume().
#define _GNU_SOURCE
#include <stdatomic.h>
#include "dispatch.h"
#ifdef COMPLEX_CASE
#include "../workload.h"
#define CHECK REQUIRE
#define now_ns nanos
#define n rows
#else
#include "../olap.h"
#endif
static _Atomic int allocated;
static int epoch;
static _Thread_local int last_epoch, slot;
static int worker(void) {
    if(last_epoch!=epoch) {
        slot=atomic_fetch_add(&allocated,1);
        CHECK(slot<NTHREAD);
        last_epoch=epoch;
    }
    return slot;
}
#ifdef COMPLEX_CASE
enum { CAP=131072 };
typedef struct { int64_t x,y; int head; } bucket;
static bucket *index_table;
static int *links;
static result_row *tables[NTHREAD], *merged;
static unsigned hash_pair(int64_t x,int64_t y) {
    uint64_t h=(uint64_t)x*0x9e3779b97f4a7c15ULL ^ (uint64_t)y*0xbf58476d1ce4e5b9ULL;
    return (h^(h>>32))&(CAP-1);
}
static result_row *find_group(result_row *t,int64_t x,int64_t y) {
    unsigned h=hash_pair(x,y);
    while(t[h].rows && (t[h].x!=x || t[h].y!=y)) h=(h+1)&(CAP-1);
    t[h].x=x; t[h].y=y;
    return t+h;
}
static bucket *find_key(int64_t x,int64_t y) {
    unsigned h=hash_pair(x,y);
    while(index_table[h].head && (index_table[h].x!=x || index_table[h].y!=y)) h=(h+1)&(CAP-1);
    return index_table+h;
}
static void setup(void) {
    if(mode!=SPARSE) {
        index_table=calloc(CAP,sizeof(bucket));
        links=malloc(dim_rows*sizeof(int));
        CHECK(index_table && links);
        for(size_t j=0;j<dim_rows;j++) {
            bucket *p=find_key(dx[j],dy[j]);
            p->x=dx[j]; p->y=dy[j]; links[j]=p->head; p->head=j+1;
        }
    }
    merged=calloc(CAP,sizeof(result_row));
    CHECK(merged);
    for(int i=0;i<NTHREAD;i++) {
        tables[i]=calloc(CAP,sizeof(result_row));
        CHECK(tables[i]);
    }
}
static void add(result_row *r,int valid,double val) {
    r->rows++;
    if(valid) { r->valid++; r->sum+=val; }
}
void consume(int s,int e) {
    result_row *t=tables[worker()];
    for(int i=s;i<e;i++) {
        int valid=(mask[i/64]>>(i%64))&1;
        if(mode==SPARSE) add(find_group(t,shard[i],item[i]),valid,price[i]);
        else if(mode!=FILTERED || (valid && price[i]>=500)) {
            int k=find_key(shard[i],item[i])->head;
            while(k) {
                int j=k-1;
                add(find_group(t,shard[i],category[j]),valid,price[i]*weights[j]);
                k=links[j];
            }
        }
    }
}
static void finish(void) {
    for(int i=0;i<NTHREAD;i++) {
        for(result_row *r=tables[i];r!=tables[i]+CAP;r++) if(r->rows) {
            result_row *z=find_group(merged,r->x,r->y);
            z->rows+=r->rows; z->valid+=r->valid; z->sum+=r->sum;
        }
        free(tables[i]);
    }
    free(index_table); free(links);
}
static void verify(void) {
    size_t count=0;
    memset(seen,0,sizeof(seen));
    for(result_row *r=merged;r!=merged+CAP;r++) if(r->rows) {
        check_row(r->x,r->y,r->sum,r->valid!=0,r->valid,r->rows);
        count++;
    }
    CHECK(count==groups);
    free(merged);
}
#else
static double *local,*result,*lookup;
static int stride;
static void setup(void) {
    stride=query==GROUP?k:16;
    local=calloc(NTHREAD*stride,sizeof(double));
    result=calloc(stride,sizeof(double));
    CHECK(local && result);
    if(query==JOIN) {
        lookup=malloc(k*sizeof(double));
        CHECK(lookup);
        for(int i=0;i<k;i++) lookup[dimkey[i]]=weight[i];
    }
}
void consume(int s,int e) {
    double *p=local+stride*worker();
    double total=0;
    switch(query) {
    case GROUP:
        for(int i=s;i<e;i++) p[key[i]]+=price[i];
        return;
    case JOIN:
        #pragma omp simd reduction(+:total)
        for(int i=s;i<e;i++) total+=lookup[key[i]];
        break;
    case FILTER:
        #pragma omp simd reduction(+:total)
        for(int i=s;i<e;i++)
            if(day[i]>=365 && day[i]<730 && disc[i]>=5 && disc[i]<8) total+=price[i]*disc[i];
        break;
    case REDUCE:
        #pragma omp simd reduction(+:total)
        for(int i=s;i<e;i++) total+=price[i]*disc[i];
    }
    *p+=total;
}
static void finish(void) {
    for(int i=0;i<NTHREAD;i++) for(int j=0;j<stride;j++) result[j]+=local[i*stride+j];
    free(local); free(lookup);
}
static void verify(void) {
    for(int j=0;j<(query==GROUP?k:1);j++) CHECK(result[j]==oracle[j]);
    free(result);
}
#endif
int main(int argc,char **argv) {
#ifdef COMPLEX_CASE
    generate_data(argc,argv);
    CHECK(workers==NTHREAD);
#else
    generate(argc,argv);
    CHECK(threads==NTHREAD);
#endif
    start_pools();
    const char *engines[]={"duck","ray","vk"};
    int seed=atoi(getenv("ORDER")?getenv("ORDER"):"0")%3;
    for(int r=-1;r<6;r++) for(int pos=0;pos<3;pos++) {
        int engine=(seed+3+r+(r<3?pos:2-pos))%3;
        epoch++;
        allocated=0;
        uint64_t start=now_ns();
        setup();
        dispatch(engine,n);
        finish();
        uint64_t dt=now_ns()-start;
        verify();
        if(r>=0) printf("%d,%s,%llu\n",pos,engines[engine],(unsigned long long)dt);
    }
    stop_pools();
}
