#!/bin/sh
# Run on an idle host. Every pass has a fresh output file.
set -eu
O=$(realpath "$1")
mkdir "$2"
for suite in native rayx equal perfect operator; do
    python3 -B bench/layers/run.py "$2/${suite}0.csv" "$O" "$suite" 0
done
python3 -B bench/layers/hot.py "$2/hot.csv" "$O"
python3 -B bench/layers/run.py "$2/clean1.csv" "$O" clean 1
python3 -B bench/layers/pair_check.py "$2/pair_check.csv" "$O"
python3 -B bench/layers/report.py "$2" >"$2/TABLES.md"
