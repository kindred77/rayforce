#!/bin/sh
# Build the prior round's adapters against *unmodified* upstream snapshots.
# Usage: sh bench/baselines.sh DUCKDB_SRC RAYFORCE_SRC OUT
set -eu
D=$(realpath "$1")
R=$(realpath "$2")
mkdir -p "$3"
OUT=$(realpath "$3")
cd "$(dirname "$0")"
db_sha=cab8beba77501f2ee5cd8e2ec3f6f1ce09fee244
ray_sha=47cba340b8aceefe8528195c18d193ff72289899
check_tree() {
    if [ -e "$1/.git" ]; then
        test "$(git -C "$1" rev-parse HEAD)" = "$2"
        test -z "$(git -C "$1" status --porcelain --untracked-files=no)"
    else
        echo "Using source archive $1, verify $2 before extraction" >&2
    fi
}
check_tree "$D" "$db_sha"
check_tree "$R" "$ray_sha"
cmake -S "$D" -B "$D/build/cloud" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DNATIVE_ARCH=ON -DCXX_EXTRA=-ffp-contract=fast -DENABLE_UNITTEST_CPP_TESTS=OFF \
    '-DSKIP_EXTENSIONS=icu;parquet' -DGIT_COMMIT_HASH="$db_sha"
cmake --build "$D/build/cloud" -j4 --target libduckdb.so
g++ -std=c++17 -O3 -DNDEBUG -march=native -ffp-contract=fast \
    -I"$D/src/include" -I"$D/third_party/fmt/include" dquery.cpp \
    -L"$D/build/cloud/src" -lduckdb -Wl,-rpath,"$D/build/cloud/src" -pthread -o "$OUT/dbquery"
make -C "$R" -j3 CC=gcc RAY_MARCH=native lib
gcc -I"$R/include" -I"$R/src" -std=c17 -fPIC -O3 -march=native -funroll-loops \
    -fomit-frame-pointer -fno-math-errno -falign-functions=64 -fassociative-math \
    -ffp-contract=fast -fno-signed-zeros -fno-trapping-math rquery.c "$R/librayforce.a" \
    -lm -pthread -o "$OUT/rayquery"
