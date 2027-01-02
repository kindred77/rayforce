"""Run from kernel/. Keep one writer per fresh CSV."""
import csv, os, random, subprocess, sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from compare import CASES

def run():
    dest, binaries, suite, repeat = sys.argv[1:]
    assert suite in ('native','rayx','equal','perfect','operator')
    rng=random.Random(72911)
    with open(dest,'x') as f:
        write=csv.writer(f,lineterminator='\n').writerow
        write(['suite','case','rows','pass','position','engine','rep','ns'])
        for n in (10_000_000,100_000_000):
            for name,args in list(CASES.items())+[(s,(j,)) for j,s in enumerate(('sparse','filtered_join','expand_join'))]:
                x=len(args)==1
                params=[args[0],n,4,*args[1:]]
                if suite=='equal':
                    exe='eqx' if x else 'eq'
                    cmd=['taskset','-c','0,2,3,4',str(Path(binaries)/exe),*map(str,params)]
                    print(n,name,flush=True)
                    lines=subprocess.check_output(cmd,text=True,env=dict(os.environ,ORDER=str(rng.randrange(3))),timeout=900).splitlines()
                    assert len(lines)==18
                    for i,line in enumerate(lines):
                        pos,e,ns=line.split(',')
                        assert int(ns)>0
                        write([suite,name,n,repeat,pos,e,i//3,ns])
                    f.flush()
                    continue
                engines=['vk','duck','ray','L3'] if suite=='native' else ['vk','duck','ray']
                if suite in ('perfect','operator'):
                    if x or args[0]!=1: continue
                    if suite=='perfect': engines=['duck','L3']
                    else: params[2]=1
                rng.shuffle(engines)
                if int(repeat)%2: engines.reverse()
                for pos,e in enumerate(engines):
                    if suite=='rayx' and (not x or e!='ray'): continue
                    if suite=='native' and x and e=='ray': continue
                    env=dict(os.environ)
                    env.pop('L3',None)
                    env.pop('NO_KEY_STATS',None)
                    if e=='L3': env['L3']='1'
                    exe=('duck' if e=='L3' else e)+('x' if x else '')
                    if suite=='perfect': env['PERFECT']='1'
                    if suite in ('operator','perfect'): exe='op_'+exe
                    cmd=['taskset','-c','0,2,3,4',str(Path(binaries)/exe),*map(str,params)]
                    if suite=='operator':
                        env['OPERATOR']='1'
                        cmd[2]='0'
                    print(n,name,e,flush=True)
                    lines=subprocess.check_output(cmd,text=True,env=env,timeout=900).splitlines()
                    assert len(lines)==3
                    for i,line in enumerate(lines):
                        ns=int(line.split(',')[0])
                        assert ns>0
                        write([suite,name,n,repeat,pos,e,i,ns])
                    f.flush()
if __name__=='__main__': run()
