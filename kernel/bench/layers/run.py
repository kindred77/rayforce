"""Run from kernel/. Keep one writer per fresh CSV."""
import csv, os, random, subprocess, sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from compare import CASES

def run():
    dest, binaries, suite, repeat = sys.argv[1:]
    assert suite in ('native','rayx','equal','perfect','operator','clean')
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
                engines=['vk','duck','ray','L3'] if suite in ('native','clean') else ['vk','duck','ray']
                if suite in ('perfect','operator'):
                    if x or args[0]!=1: continue
                    if suite=='perfect': engines=['duck','L3']
                    else: params[2]=1
                rng.shuffle(engines)
                if suite=='clean': engines.remove('L3')
                if int(repeat)%2: engines.reverse()
                for pos,e in enumerate(engines):
                    if suite=='rayx' and (not x or e!='ray'): continue
                    if suite=='native' and x and e=='ray': continue
                    env=dict(os.environ)
                    env.pop('L3',None)
                    for var in ('NO_KEY_STATS','OPERATOR','PERFECT','PAIR','PLAN'):
                        env.pop(var,None)
                    if e=='L3': env['L3']='1'
                    exe=('duck' if e=='L3' else e)+('x' if x else '')
                    if suite=='clean' and not x and args[0]==1 and args[1]==65536:
                        env['PERFECT']='1'
                    paired=suite=='clean' and e=='duck'
                    if paired:
                        env['PAIR']=str((list(CASES).index(name) if not x else args[0])%2 ^ int(n==100000000) ^ (int(repeat)%2))
                        env['PLAN']='1'
                    if suite=='perfect': env['PERFECT']='1'
                    if suite in ('operator','perfect'): exe='op_'+exe
                    cmd=['taskset','-c','0,2,3,4',str(Path(binaries)/exe),*map(str,params)]
                    if suite=='operator':
                        env['OPERATOR']='1'
                        cmd[2]='0'
                    print(n,name,e,flush=True)
                    process=subprocess.run(cmd,text=True,env=env,timeout=900,stdout=subprocess.PIPE,
                                           stderr=subprocess.PIPE if paired else None)
                    if paired:
                        plans=Path(dest).with_suffix('.plans')
                        with plans.open('a') as log:
                            print(n,name,'L3 first' if int(env['PAIR']) else 'L2 first',file=log)
                            print(process.stderr.rstrip(),file=log)
                    process.check_returncode()
                    lines=process.stdout.splitlines()
                    labels=(['L3','duck'] if int(env['PAIR']) else ['duck','L3']) if paired else [e]
                    assert len(lines)==3*len(labels)
                    for i,line in enumerate(lines):
                        ns=int(line.split(',')[0])
                        assert ns>0
                        write([suite,name,n,repeat,pos,labels[i//3],i%3,ns])
                    f.flush()
if __name__=='__main__': run()
