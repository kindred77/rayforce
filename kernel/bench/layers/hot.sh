#!/bin/sh
set -eu
D=$(realpath "$1")
R=$(realpath "$2")
O=$(realpath "$3")
cd bench/layers
flags="-O3 -march=native -DNDEBUG -ffp-contract=fast"
gcc -std=c17 $flags -c hot.c -o "$O/h.o"
g++ -std=c++17 $flags -I"$D/src/include" -I"$D/third_party/fmt/include" primitive.cpp "$O/h.o" \
    -L"$D/build/cloud/src" -Wl,-rpath,"$D/build/cloud/src" -lduckdb -pthread -o "$O/h_duck"
gcc -std=c17 $flags -fopenmp-simd -D_GNU_SOURCE primitive.c "$O/h.o" ../../libvk.a -pthread -o "$O/h_vk"
gcc -std=c17 $flags -DRAY -I"$R/include" -I"$R/src" -funroll-loops -fomit-frame-pointer \
   -fno-math-errno -falign-functions=64 -fassociative-math -fno-signed-zeros -fno-trapping-math \
   hot.c primitive.c "$R/librayforce.a" -lm -pthread -o "$O/h_ray"
