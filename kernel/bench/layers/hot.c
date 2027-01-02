#define _GNU_SOURCE
#include "../common.h"
#ifdef RAY
#include "rayforce.h"
#include "ops/ops.h"
#include "mem/heap.h"
#endif
extern void primitive(double*,double*,double*,int64_t*,int,int,int);
static _Alignas(64) double a[8192],b[8192],z[8192];
static _Alignas(64) int64_t idx[8192];
int main(int argc,char **argv) {
    CHECK(argc==4);
    int len=atoi(argv[1]), rows=atoi(argv[2]), gather=atoi(argv[3]);
    CHECK(len>=1 && len<=8192 && rows>=len);
#ifdef RAY
    ray_heap_init();
#endif
    for(int i=0;i<len;i++) {
        a[i]=xval(i); b[i]=yval(i); idx[i]=(i*719+17)%len;
    }
    for(int i=-1;i<5;i++) {
        for(int j=0;j<len;j++) z[j]=1e99;
        int64_t start=now_ns();
        primitive(a,b,z,idx,len,rows/len,gather);
        int64_t dt=now_ns()-start;
        for(int j=0;j<len;j++) CHECK(z[j]==(gather?a[idx[j]]:a[j]*b[j]));
        if(i>=0) printf("%lld\n",(long long)dt);
    }
#ifdef RAY
    ray_heap_destroy();
#endif
}
