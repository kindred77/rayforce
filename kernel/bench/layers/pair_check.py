"""Investigate the wide L3 range for the 10M single-key join, without replacing any samples."""
import csv
import os
import subprocess
import sys
from pathlib import Path
with open(sys.argv[1],"x") as f:
    write=csv.writer(f,lineterminator='\n').writerow
    write(['case','rows','pass','first','engine','rep','ns'])
    for j in range(6):
        env=dict(os.environ,PAIR=str(j%2))
        for var in ('NO_KEY_STATS','OPERATOR','PERFECT','PLAN','L3'):
            env.pop(var,None)
        cmd=['taskset','-c','0,2,3,4',str(Path(sys.argv[2])/'duck'),'2','10000000','4','4096','0']
        lines=subprocess.check_output(cmd,text=True,env=env,timeout=180).splitlines()
        labels=['L3','duck'] if j%2 else ['duck','L3']
        assert len(lines)==6
        for i,s in enumerate(lines):
            assert int(s)>0
            write(['join_sum',10000000,j,labels[0],labels[i//3],i%3,s])
        f.flush()
