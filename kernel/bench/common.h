#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"check failed %s at %s:%d\n",#x,__FILE__,__LINE__);exit(2);} } while(0)
#define BARRIER(x) __asm__ volatile(""::"r"(x):"memory")
enum Mode {ADD,MUL,GT,IADD,CHAIN,ALLOC,NULLADD,EXPR,RAW,VEC,REF,PUSH,DISPATCH,STREAM};
static const char *names[]={"add","mul","gt","iadd","chain","allocadd","nulladd","expr","raw","vec","ref","push","dispatch","stream"};
static int mode,threads,n,grain,batch;
static inline double xval(int i){return ((i*7919u+17)%4093)-2046.;}
static inline double yval(int i){return ((i*109u+31)%2039)-1019.;}
static inline int missing(int i){return ((i*2654435761u)>>28)==0;}
static double expected(int i){
 double a=xval(i),b=yval(i);
 return mode==GT?a>b:mode==MUL?a*b:mode==CHAIN||mode==EXPR||mode==STREAM||mode==PUSH?a*b+a:a+b;
}
static double *xbuf,*ybuf,*tmpbuf,*outbuf;
static void parse_args(int argc,char **argv){
 CHECK(argc==6);
 for(mode=0;mode<=STREAM;mode++)if(!strcmp(names[mode],argv[1]))break;
 CHECK(mode<=STREAM);
 n=atoi(argv[2]);threads=atoi(argv[3]);grain=atoi(argv[4]);batch=atoi(argv[5]);
 CHECK(n>0&&grain>0&&batch>0&&n%grain==0&&grain%batch==0);
 if(mode>=PUSH){
  xbuf=(double*)aligned_alloc(64,n*8); ybuf=(double*)aligned_alloc(64,n*8);
  tmpbuf=(double*)aligned_alloc(64,n*8);outbuf=(double*)aligned_alloc(64,n*8);
  for(int i=0;i<n;i++){xbuf[i]=xval(i);ybuf[i]=yval(i);tmpbuf[i]=outbuf[i]=0;}
 }
}
#ifdef __cplusplus
extern "C" {
#endif
void push_body(double*,double*,double*,double*,int,int,int,int);
#ifdef __cplusplus
}
#endif
static void work(int s,int e){
 push_body(xbuf,ybuf,tmpbuf,outbuf,s,e,batch,mode==DISPATCH);
}
static void validate_push(void){
 for(int i=0;i<n;i++)if(mode!=DISPATCH||i%grain==0)CHECK(outbuf[i]==expected(i));
}
static int64_t now_ns(void){
 struct timespec t;clock_gettime(CLOCK_MONOTONIC_RAW,&t);
 return t.tv_sec*1000000000LL+t.tv_nsec;
}
typedef void (*run_fn)(int);
static void measure(run_fn f){
 f(1);
 int r=1; int64_t elapsed;
 do{
   int64_t start=now_ns();
   for(int j=0;j<r;j++){f(0);BARRIER(&n);}
   elapsed=now_ns()-start;
   if(elapsed<3000000)r*=2;
 }while(elapsed<3000000);
 r=(int)(r*(30000000./elapsed))+1;
 int64_t start=now_ns();
 for(int i=0;i<r;i++){f(0);BARRIER(&n);}
 elapsed=now_ns()-start;
 f(1);
 printf("%ld,%d\n",(long)elapsed,r);
}
