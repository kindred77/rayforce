#!/bin/sh
# Run in kernel/. Use already-built, pinned originals (see bench/baselines.sh).
set -eu
D=$(realpath "$1")
R=$(realpath "$2")
mkdir -p "$3"
O=$(realpath "$3")
test -f "$D/build/cloud/src/libduckdb.so"
test -f "$R/librayforce.a"
sh bench/layers/c.sh "$R" "$O"
sh bench/layers/duck.sh "$D" "$O"
sh bench/layers/equal.sh "$D" "$R" "$O"
sh bench/layers/hot.sh "$D" "$R" "$O"
