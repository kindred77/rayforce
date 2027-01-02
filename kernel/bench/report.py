"""Validate row/round coverage before rendering the scale report."""
import csv
import sys
from pathlib import Path
from statistics import median
from compare import CASES

def check(ok, key):
    if not ok:
        raise ValueError(key)

def read(file):
    with file.open() as f:
        return list(csv.DictReader(f))

root = Path(sys.argv[1])
scale = read(root/"scale.csv")
check(len(scale)==192,"incomplete scale run")
print("## Original OLAP operators, four threads\n")
print("|Rows|Workload|DuckDB ms|Rayforce ms|VK1 ms|VK2 ms|VK2 vs faster database|VK2 time vs VK1|")
print("|---:|---|---:|---:|---:|---:|---:|---:|")
for n in ["10000000","100000000"]:
    for name in CASES:
        case = [x for x in scale if x["rows"]==n and x["case"]==name]
        check(len(case)==16,(n,name))
        times = []
        for e in ["duckdb","rayforce","vk1","vk2"]:
            group = [x for x in case if x["engine"]==e]
            for field in ["round","position"]:
                check(sorted(int(x[field]) for x in group)==list(range(4)),field)
            for x in group:
                check(x["threads"]=="4" and int(x["ns"])/int(x["iterations"])/1e6==float(x["ms"]),x)
            times.append(median(float(x["ms"]) for x in group))
        d,r,a,b = times
        print(f"|{n}|{name}|{d:.2f}|{r:.2f}|{a:.2f}|{b:.2f}|{min(d,r)/b:.2f}×|{100*(b/a-1):+.1f}%|")

complex_rows = read(root/"complex.csv")
check(len(complex_rows)==36,"incomplete complex run")
print("\n## Generic hash pipeline, four threads\n")
print("|Rows|Workload|Groups|Aggregate inputs|DuckDB ms|VK2 ms|DuckDB time / VK2 time|VK pool peak MiB|VK peak RSS MiB|")
print("|---:|---|---:|---:|---:|---:|---:|---:|---:|")
for n in ["10000000","100000000"]:
    for name in ["sparse","filtered_join","expand_join"]:
        case = [x for x in complex_rows if x["rows"]==n and x["case"]==name]
        check(len(set((x["groups"],x["matched_rows"]) for x in case))==1,(n,name))
        times = []
        for e in ["db","vk"]:
            group = [x for x in case if x["engine"]==e]
            check(sorted(int(x["round"]) for x in group)==[0,1,2],e)
            times.append(median(int(x["ns"]) for x in group)/1e6)
        d,v = times
        peak = max(int(x["pool_peak_bytes"]) for x in group)/1048576
        rss = max(int(x["rss_kib"]) for x in group)/1024
        check(0<peak<=128 and d>0 and v>0,(n,name))
        print(f'|{n}|{name}|{case[0]["groups"]}|{case[0]["matched_rows"]}|{d:.2f}|{v:.2f}|{d/v:.2f}×|{peak:.2f}|{rss:.1f}|')
