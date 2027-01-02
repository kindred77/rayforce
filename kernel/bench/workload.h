// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr,"%s:%d %s\n",__FILE__,__LINE__,#c); exit(2); } } while(0)
enum { SHARDS=128, ITEMS=512, DOMAIN=SHARDS*ITEMS, CATEGORIES=31 };
enum { SPARSE, FILTERED, EXPAND };
typedef struct { int64_t x,y,rows,valid; double sum; } result_row;
static int mode, workers;
static size_t rows, dim_rows;
static int64_t *shard, *item, dx[2*DOMAIN], dy[2*DOMAIN], category[2*DOMAIN];
static double *price, weights[2*DOMAIN];
static uint64_t *mask;
static result_row expected[DOMAIN];
static unsigned char seen[DOMAIN];
static size_t groups, matches;

static int64_t region(int id) { return -INT64_C(7000000000000) + (id%SHARDS)*1000003; }
static int64_t sku(int id) { return INT64_C(9000000000000) + (id/SHARDS)*1000033; }
static int cat(int id, int copy) { return ((id/SHARDS)*7+copy*13)%CATEGORIES; }
static int weight(int id, int copy) { return (id+3*copy)%17+1; }

static void reference(size_t slot, int64_t x, int64_t y, double value, int valid) {
    result_row *r = expected+slot;
    if (!r->rows) groups++;
    r->x=x; r->y=y; r->rows++;
    if (valid) { r->sum+=value; r->valid++; }
    matches++;
}

static void generate_data(int argc, char **argv) {
    REQUIRE(argc==4);
    mode=atoi(argv[1]);
    rows=strtoull(argv[2],NULL,10);
    workers=atoi(argv[3]);
    REQUIRE(mode>=0 && mode<=EXPAND && rows>0 && rows<=100000000 && workers>0 && workers<=64);
    shard=(int64_t*)malloc(rows*sizeof(*shard));
    item=(int64_t*)malloc(rows*sizeof(*item));
    price=(double*)malloc(rows*sizeof(*price));
    mask=(uint64_t*)calloc((rows+63)/64,sizeof(*mask));
    REQUIRE(shard && item && price && mask);
    // Two distinct payloads per matched key. The permutation is coprime to DOMAIN.
    for (int i=0; i<DOMAIN; i++) {
        int id=(i*719+17)%DOMAIN;
        if (id%19==0) continue;
        for (int c=0;c<2;c++) {
            dx[dim_rows]=region(id); dy[dim_rows]=sku(id);
            category[dim_rows]=cat(id,c); weights[dim_rows]=weight(id,c);
            dim_rows++;
        }
    }
    for (size_t i=0; i<rows; i++) {
        uint32_t x=(uint32_t)i+456789u;
        x ^= x>>16; x *= 0x7feb352du; x ^= x>>15; x *= 0x846ca68bu; x ^= x>>16;
        int id=x%DOMAIN, valid=i%32!=0;
        shard[i]=region(id); item[i]=sku(id);
        price[i]=(int)(x>>16)%2001-1000;
        if (valid) mask[i/64] |= UINT64_C(1) << (i%64);
        if (mode==SPARSE) {
            reference(id,shard[i],item[i],price[i],valid);
        } else if (id%19 && (mode==EXPAND || (valid && price[i]>=500))) {
            for (int c=0;c<2;c++) {
                int y=cat(id,c);
                reference(y*SHARDS+id%SHARDS,shard[i],y,price[i]*weight(id,c),valid);
            }
        }
    }
}

static void check_row(int64_t x, int64_t y, double sum, int has_sum, int64_t valid, int64_t count) {
    REQUIRE(x>=region(0) && x<=region(SHARDS-1));
    if (mode==SPARSE) REQUIRE(y>=sku(0) && y<=sku(DOMAIN-1));
    else REQUIRE(y>=0 && y<CATEGORIES);
    size_t slot=(x-region(0))/1000003 + SHARDS*(mode==SPARSE ? (y-sku(0))/1000033 : y);
    result_row *r=expected+slot;
    REQUIRE(!seen[slot] && r->rows && x==r->x && y==r->y && count==r->rows);
    REQUIRE(valid==r->valid && has_sum==(valid!=0) && (!valid || r->sum==sum));
    seen[slot]=1;
}

static uint64_t nanos(void) {
    struct timespec ts;
    REQUIRE(!clock_gettime(CLOCK_MONOTONIC_RAW,&ts));
    return (uint64_t)ts.tv_sec*1000000000 + ts.tv_nsec;
}

static void record(uint64_t elapsed, size_t peak) {
    struct rusage usage;
    REQUIRE(!getrusage(RUSAGE_SELF,&usage));
    printf("%llu,%zu,%zu,%zu,%ld\n",(unsigned long long)elapsed,groups,matches,peak,usage.ru_maxrss);
    fflush(stdout);
}

static void release_data(void) {
    free(shard); free(item); free(price); free(mask);
}
