"""Cross-check the CSV from a 12-round run and print its Markdown table."""
import collections
import csv
import itertools
from pathlib import Path
import statistics
import sys

from compare import ENGINES, WORK

root = Path(sys.argv[1])
with (root/'samples.csv').open() as f:
    rows = list(csv.DictReader(f))
with (root/'summary.csv').open() as f:
    summary = list(csv.DictReader(f))

def require(ok, key):
    if not ok:
        raise ValueError(key)

def case(row):
    return row['case'], int(row['threads'])

require(len(rows) == 432 and len(summary) == 12, 'sample count')
require([case(row) for row in summary] == WORK, 'case order')
print('|Workload|Threads|DuckDB ms|Rayforce ms|VK ms|Speedup vs faster baseline|Wins vs both|')
print('|---|---:|---:|---:|---:|---:|---:|')
for s in summary:
    key = case(s)
    timings = {e:[] for e in ENGINES}
    orders = collections.Counter()
    for i in range(12):
        trial = [r for r in rows if case(r) == key and int(r['round']) == i]
        require([int(x['position']) for x in trial] == [0,1,2], key)
        orders[tuple(x['engine'] for x in trial)] += 1
        for r in trial:
            ms = int(r['elapsed_ns']) / int(r['iterations']) / 1e6
            require(ms > 0 and ms == float(r['ms']), key)
            timings[r['engine']].append(ms)
    require(orders == {o:2 for o in itertools.permutations(ENGINES)}, key)
    for e in ENGINES:
        q = statistics.quantiles(timings[e],n=4,method='inclusive')
        require(q == [float(s[e+'_'+field]) for field in ('p25','median','p75')], key)
    d,a,v = (statistics.median(timings[e]) for e in ENGINES)
    speed = min(d,a)/v
    wins = sum(z < min(x,y) for x,y,z in zip(*(timings[e] for e in ENGINES)))
    require(speed == float(s['best_baseline_over_vk']) and wins == int(s['vk_wins_both']), key)
    print(f'|{key[0]}|{key[1]}|{d:.3f}|{a:.3f}|{v:.3f}|{speed:.2f}×|{wins}/12|')
