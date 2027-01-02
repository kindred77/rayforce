"""Rotate pinned programs, using the previous numeric generator and timer."""
import argparse
import csv
from pathlib import Path
import random
import statistics
import subprocess

from compare import CASES

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("baseline", type=Path)
    parser.add_argument("old_vk", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    programs = {"duckdb":args.baseline/"dbquery", "rayforce":args.baseline/"rayquery",
                "vk1":args.old_vk, "vk2":Path("vk-query")}
    rng = random.Random(202611)
    args.output.mkdir(parents=True, exist_ok=False)
    with (args.output/"scale.csv").open("w",newline="") as f:
        write = csv.writer(f,lineterminator="\n").writerow
        write(["case","rows","threads","round","position","engine","ns","iterations","ms"])
        for rows in [10_000_000,100_000_000]:
            for name,(query,k,skew) in CASES.items():
                order = list(programs)
                rng.shuffle(order)
                times = {e:[] for e in order}
                for i in range(4):
                    for pos,engine in enumerate(order):
                        cmd = ["taskset","-c","0,2,3,4",str(programs[engine].resolve()),
                               *map(str,(query,rows,4,k,skew))]
                        dt,r = map(int,subprocess.check_output(cmd,timeout=300,text=True).split(","))
                        ms = dt/r/1e6
                        times[engine].append(ms)
                        write([name,rows,4,i,pos,engine,dt,r,ms])
                        f.flush()
                    order = order[1:]+order[:1]
                print(rows,name,{e:round(statistics.median(v),3) for e,v in times.items()},flush=True)

if __name__ == "__main__":
    main()
