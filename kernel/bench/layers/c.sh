#!/bin/sh
set -eu
R=$(realpath "$1")
O=$2
make -B libvk.a
gcc -std=c17 -fopenmp-simd -O3 -march=native -DDIRECT bench/query.c libvk.a -pthread -o "$O/vk"
gcc -std=c17 -fopenmp-simd -O3 -march=native bench/complex.c libvk.a -pthread -o "$O/vkx"
build() {
 gcc -I"$R/include" -I"$R/src" -std=c17 -fPIC -O3 -march=native -funroll-loops \
    -fomit-frame-pointer -fno-math-errno -falign-functions=64 -fassociative-math \
    -ffp-contract=fast -fno-signed-zeros -fno-trapping-math -DDIRECT "$@" "$R/librayforce.a" -lm -pthread
}
build bench/rquery.c -o "$O/ray"
build bench/layers/rayx.c -o "$O/rayx"
cp "$O/vk" "$O/op_vk"
cp "$O/ray" "$O/op_ray"
