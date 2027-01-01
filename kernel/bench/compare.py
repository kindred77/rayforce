"""Balanced three-way OLAP comparison. Run from kernel/ after make vk-query."""
import argparse
import csv
import itertools
from pathlib import Path
import random
import statistics as st
import subprocess

CASES = dict(sum_product=(3,1,0), filter_sum=(0,1,0), group16=(1,16,0),
             group64k=(1,65536,0), skew64k=(1,65536,1), join_sum=(2,4096,0))
ENGINES = ('duckdb', 'rayforce', 'vk')
WORK = list(itertools.product(CASES, (1,4)))

def measure(program, case, threads):
    query, k, skew = CASES[case]
    args = ['taskset','-c','0' if threads == 1 else '0,2,3,4',str(program.resolve()),
            *map(str,(query, 1048576, threads, k, skew))]
    dt, count = map(int,subprocess.check_output(args, text=True, timeout=90).strip().split(','))
    if min(dt, count) <= 0:
        raise ValueError(args)
    return dt, count, dt/count/1e6

def main():
    p = argparse.ArgumentParser()
    p.add_argument('baseline', type=Path, help='directory with dbquery and rayquery')
    p.add_argument('out', type=Path)
    p.add_argument('--rounds', type=int, default=12)
    p.add_argument('--seed', type=int, default=1268352339)
    args = p.parse_args()
    if args.rounds <= 0 or args.rounds % 6:
        p.error('use a positive multiple of 6 rounds')
    programs = dict(zip(ENGINES, (args.baseline/'dbquery', args.baseline/'rayquery', Path('vk-query'))))
    rng = random.Random(args.seed)
    orders = {}
    for case in WORK:
        orders[case] = list(itertools.permutations(ENGINES)) * (args.rounds//6)
        rng.shuffle(orders[case])
    results = {case:{e:[] for e in ENGINES} for case in WORK}
    args.out.mkdir(parents=True, exist_ok=False)
    with (args.out/'samples.csv').open('w', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['round','position','engine','case','threads','elapsed_ns','iterations','ms'])
        for i in range(args.rounds):
            for case in rng.sample(WORK,len(WORK)):
                for pos,e in enumerate(orders[case][i]):
                    dt,count,ms = measure(programs[e],*case)
                    writer.writerow([i,pos,e,*case,dt,count,ms])
                    f.flush()
                    results[case][e].append(ms)
            print('round',i+1,flush=True)
    with (args.out/'summary.csv').open('w',newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['case','threads',*[e+'_'+q for e in ENGINES for q in ('p25','median','p75')],
                         'best_baseline_over_vk','vk_wins_both'])
        for case,r in results.items():
            d,a,v = (r[e] for e in ENGINES)
            speed = min(st.median(d),st.median(a))/st.median(v)
            wins = sum(x < min(y,z) for x,y,z in zip(v,d,a))
            writer.writerow([*case,*itertools.chain.from_iterable(
                st.quantiles(r[e],n=4,method='inclusive') for e in ENGINES),speed,wins])
            print(*case, *(round(st.median(r[e]),3) for e in ENGINES),round(speed,2),wins)

if __name__ == '__main__':
    main()
