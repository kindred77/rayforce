#!/bin/sh
set -eu
D=$(realpath "$1")
build() {
    g++ -std=c++17 -O3 -march=native -DNDEBUG -ffp-contract=fast -DDIRECT \
        -I"$D/src/include" -I"$D/third_party/fmt/include" "$@" -L"$D/build/cloud/src" \
        -Wl,-rpath,"$D/build/cloud/src" -lduckdb -pthread
}
build bench/dquery.cpp -o "$2/duck"
cp "$2/duck" "$2/op_duck"
build -DCOMPLEX_CASE bench/complex_db.cpp -o "$2/duckx"
