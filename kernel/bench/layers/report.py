"""Generate tables and reject incomplete, duplicate, unbalanced or invalid runs."""
import collections
import csv
from pathlib import Path
import statistics
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from compare import CASES

SIZES=(10_000_000,100_000_000)
NAMES=(*CASES,'sparse','filtered_join','expand_join')
ENGINES=('duck','ray','vk')
GROUP=('group16','group64k','skew64k')
ROOT=Path(sys.argv[1])
def read(name, cases, engines, reps=3):
    data=collections.defaultdict(dict)
    positions=collections.defaultdict(list)
    with (ROOT/(name+'.csv')).open() as file:
        for row in csv.DictReader(file):
            key=int(row['rows']),row['case'],row['engine']
            rep=int(row['rep'])
            assert rep not in data[key] and int(row['ns'])>0, row
            data[key][rep]=int(row['ns'])/1e6
            positions[key].append(int(row['position']))
    assert set(data)=={(n,c,e) for n in SIZES for c in cases for e in engines},name
    for key,v in data.items():
        assert set(v)==set(range(reps)),key
        if name.startswith('equal'):
            assert sorted(positions[key])==[0,0,1,1,2,2]
    return data

def m(data,n,c,e):
    return statistics.median(data[n,c,e].values())

def show(title, fields, lines):
    print('##',title+'\n')
    print('| '+' | '.join(fields)+' |')
    print('|---'*len(fields)+'|')
    for line in lines:
        print('| '+' | '.join(f'{x:.2f}' if isinstance(x,float) else str(x) for x in line)+' |')
    if title!='初测与复测波动': print()

def table(d,labels,cases):
    lines=[]
    for n in SIZES:
        for c in cases:
            values=[m(d,n,c,e) for e in ENGINES]
            lines.append([n,c,*values,*labels(n,c,values)])
    return lines

def hot():
    data=collections.defaultdict(dict)
    with (ROOT/'hot.csv').open() as f:
        for r in csv.DictReader(f):
            n,b=int(r['target']),int(r['batch'])
            key=(n,r['case'],r['engine'],b)
            rep=int(r['rep'])
            assert int(r['actual'])==n//b*b and int(r['ns'])>0 and rep not in data[key]
            data[key][rep]=int(r['ns'])/int(r['actual'])
    lines=[]
    for n in SIZES:
        for c in ('product','gather'):
            for e in ENGINES:
                candidates={}
                for b in (1024,2048,8192):
                    samples=data[n,c,e,b]
                    assert set(samples)==set(range(5))
                    candidates[b]=statistics.median(samples.values())
                lines.append([n,c,e,*[f'{t:.4f}' for t in candidates.values()],min(candidates,key=candidates.get)])
    show('L0 · 热批次原语，ns/元素',['目标行数','用例','引擎','1024','2048','8192','最快批长'],lines)

def pair_check():
    pairs=collections.defaultdict(dict)
    with (ROOT/'pair_check.csv').open() as file:
        for r in csv.DictReader(file):
            j=int(r['pass'])
            assert r['case']=='join_sum' and int(r['rows'])==10_000_000
            assert r['first']==('L3' if j%2 else 'duck')
            key=j,r['engine']
            rep=int(r['rep'])
            assert rep not in pairs[key] and int(r['ns'])>0
            pairs[key][rep]=int(r['ns'])/1e6
    lines=[]
    assert len(pairs)==12
    for j in range(6):
        assert all(set(pairs[j,e])==set(range(3)) for e in ('duck','L3'))
        d,a=[statistics.median(pairs[j,e].values()) for e in ('duck','L3')]
        lines.append([j,'L3' if j%2 else 'L2',d,a,f'{(a/d-1)*100:+.1f}%'])
    show('千万行单键连接追加复测',['进程','先执行','DuckDB L2','DuckDB L3','L3 耗时变化'],lines)

def main():
    print('# 分层实测数据\n\n除 L0 外，耗时均为毫秒中位数。每格原始样本见同目录 CSV。\n')
    clean=read('clean1',NAMES,(*ENGINES,'L3'))
    eq=read('equal0',NAMES,ENGINES,6)
    op=read('operator0',GROUP,ENGINES)
    tuning=read('perfect0',GROUP,('duck','L3'))
    rows=[]
    for n in SIZES:
        for c in NAMES:
            d,r,v,a=[m(clean,n,c,e) for e in (*ENGINES,'L3')]
            rows.append([n,c,d,r,v,a,f'{min(d,r)/v:.2f}×',f'{(a/d-1)*100:+.1f}%'])
    show('L2 原生路径与 L3 接口',['行数','用例','DuckDB','Rayforce','VK','DuckDB L3','较快原版耗时 / VK','L3 相对 L2 耗时'],rows)
    fields=['行数','用例','DuckDB','Rayforce','VK']
    show('L2 同代码调度对照',fields+['最慢 / 最快'],
         table(eq,lambda n,c,v:[f'{max(v)/min(v):.2f}×'],NAMES))
    show('L1 单线程分组',fields,table(op,lambda n,c,v:[],GROUP))
    hot()
    pair_check()
    base=collections.defaultdict(dict)
    for filename in ('native0','rayx0'):
        with (ROOT/(filename+'.csv')).open() as f:
            for r in csv.DictReader(f):
                key=int(r['rows']),r['case'],r['engine']
                assert r['rep'] not in base[key]
                base[key][r['rep']]=int(r['ns'])/1e6
    rows=[]
    for n in SIZES:
        for c in GROUP:
            rows.append([n,c,*[m(t,n,c,e) for t in (base,tuning,clean) for e in ('duck','L3')]])
    show('DuckDB 分组阈值敏感性',['行数','用例','初测默认 L2','初测默认 L3','阈值 18 L2','阈值 18 L3','复测 L2','复测 L3'],rows)
    rows=[]
    for n in SIZES:
        for c in NAMES:
            for e in (*ENGINES,'L3'):
                values=list(clean[n,c,e].values())
                assert len(base[n,c,e])==3
                rows.append([n,c,e,m(base,n,c,e),min(values),statistics.median(values),max(values)])
    show('初测与复测波动',['行数','用例','路径','初测中位','复测最小','复测中位','复测最大'],rows)
if __name__=='__main__':
    main()
