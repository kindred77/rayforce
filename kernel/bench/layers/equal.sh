#!/bin/sh
set -eu
D=$(realpath "$1")
R=$(realpath "$2")
O=$(realpath "$3")
K=$(pwd)
cd bench/layers
flags="-O3 -march=native -DNDEBUG -ffp-contract=fast"
g++ -std=c++17 $flags -I"$D/src/include" -I"$D/third_party/fmt/include" -c dispatch.cpp -o "$O/d.o"
gcc -std=c17 $flags -I"$R/include" -I"$R/src" -c dispatch.c -o "$O/r.o"
build() {
    gcc -std=c17 $flags -fopenmp-simd -c equal.c $2 -o "$O/e.o"
    g++ "$O/e.o" "$O/r.o" "$O/d.o" "$K/libvk.a" "$R/librayforce.a" \
        -L"$D/build/cloud/src" -Wl,-rpath,"$D/build/cloud/src" -lduckdb -pthread -lm -o "$O/$1"
}
build eq ""
build eqx "-DCOMPLEX_CASE"
