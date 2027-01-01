#include "common.h"
enum Query {FILTER,GROUP,JOIN,REDUCE};
static int query,k,skew;
static int64_t *key,*day,*dimkey;
static double *price,*disc,*weight,*oracle;
static int *visited;
static uint32_t mix32(uint32_t v){
 v^=v>>16;v*=0x7feb352dU;v^=v>>15;v*=0x846ca68bU;return v^(v>>16);
}
static void generate(int argc,char **argv){
 CHECK(argc==6);
 query=atoi(argv[1]);n=atoi(argv[2]);threads=atoi(argv[3]);k=atoi(argv[4]);skew=atoi(argv[5]);
 CHECK(n>0&&k>0&&query>=0&&query<=3);
 key=(int64_t*)malloc(8*n);day=(int64_t*)malloc(8*n);
 price=(double*)malloc(8*n);disc=(double*)malloc(8*n);
 dimkey=(int64_t*)malloc(k*8);weight=(double*)malloc(k*8);
 oracle=(double*)calloc(k,8);visited=(int*)calloc(k,sizeof(int));
 for(int i=0;i<k;i++){dimkey[i]=(i*719+17)%k;weight[i]=(dimkey[i]*13%63)+1;}
 for(int i=0;i<n;i++){
  key[i]=(skew&&mix32(i+7)%10<9)?0:mix32(i+1234567)%k;
  day[i]=mix32(i+2345678)%2560;
  price[i]=mix32(i+3456789)%10000+1;
  disc[i]=mix32(i+4567890)%11;
  if(query==FILTER&&day[i]>=365&&day[i]<730&&disc[i]>=5&&disc[i]<=7)oracle[0]+=price[i]*disc[i];
  if(query==GROUP)oracle[key[i]]+=price[i];
  if(query==JOIN)oracle[0]+=(key[i]*13%63)+1;
  if(query==REDUCE)oracle[0]+=price[i]*disc[i];
 }
}
static void reset_check(void){memset(visited,0,k*sizeof(int));}
static void verify_row(int64_t id,double v){
 CHECK(id>=0&&id<k&&!visited[id]);visited[id]=1;
 if(v!=oracle[id]){fprintf(stderr,"id %ld got %.17g expected %.17g\n",(long)id,v,oracle[id]);exit(2);}
}
static void check_end(void){for(int i=0;i<k;i++)CHECK(visited[i]==(oracle[i]>0));}
