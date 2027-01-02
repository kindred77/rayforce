"""Hot working set. Record actual rows (whole batches) and every candidate."""
import csv, random, subprocess, sys
from pathlib import Path
rng=random.Random(1931)
with open(sys.argv[1],"x") as f:
    write=csv.writer(f,lineterminator='\n').writerow
    write(['case','target','actual','batch','engine','rep','ns'])
    tests=[(op,n,b) for n in (10000000,100000000) for op in ('product','gather') for b in (1024,2048,8192)]
    rng.shuffle(tests)
    for op,n,b in tests:
        for e in rng.sample(['duck','ray','vk'],3):
            cmd=['taskset','-c','0',str(Path(sys.argv[2])/('h_'+e)),str(b),str(n),str(int(op=='gather'))]
            samples=subprocess.check_output(cmd,text=True,timeout=120).splitlines()
            assert len(samples)==5
            for i,ns in enumerate(samples):
                assert int(ns)>0
                write([op,n,n//b*b,b,e,i,ns])
            f.flush()
