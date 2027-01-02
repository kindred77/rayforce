"""Run one warmup plus three timed and checked calls in each process."""
import csv
import random
import subprocess
import sys
from pathlib import Path

def main():
    output = Path(sys.argv[1])
    engines = ["vk","db"]
    rng = random.Random(37119)
    cases = [(n,mode) for n in [10_000_000,100_000_000] for mode in range(3)]
    with output.open("x",newline="") as f:
        write = csv.writer(f,lineterminator="\n").writerow
        write(["rows","case","engine","round","ns","groups","matched_rows","pool_peak_bytes","rss_kib"])
        for n,mode in cases:
            workload = ["sparse","filtered_join","expand_join"][mode]
            expected = set()
            for e in rng.sample(engines,len(engines)):
                args = ["taskset","-c","0,2,3,4","./"+e+"-complex",str(mode),str(n),"4"]
                lines = subprocess.check_output(args,text=True,timeout=900).splitlines()
                if len(lines)!=3:
                    raise ValueError(lines)
                for r,line in enumerate(lines):
                    dt,groups,count,peak,rss = map(int,line.split(","))
                    expected.add((groups,count))
                    if dt<=0 or len(expected)!=1 or peak > 128*1024*1024:
                        raise ValueError(line)
                    write([n,workload,e,r,dt,groups,count,peak or "",rss])
                f.flush()
                print(n,workload,e,lines,flush=True)

if __name__ == "__main__":
    main()
