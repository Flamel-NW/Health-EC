"""Check a saved grid or locked comparison without any workflow dependency."""
from array import array
from collections import Counter, defaultdict
import csv
import hashlib
import math
from pathlib import Path
import re
import sys

LIMITS = {'tight':4250000, 'wide':6000000}
BUDGETS = ('low','mid','high')
GRID = {k:[k] for k in ('direct','eager1','eager2','eager1_cache','eager2_cache')}
GRID['cache'] = ['cache_15','cache_25']
for family in ('delay','delay_cache'):
    GRID[family]=[f'{family}_{n}_{t}' for n in (1,2) for t in (8,12,15,20)]
COSTS = 'data parity extra clipped decode reconstructed hits fills peak occupancy'.split()
PLANS = ['none']+[f'{b}_{j}' for b in BUDGETS for j in range(8)]


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def read(path):
    with path.open(newline='') as f:
        return list(csv.DictReader(f))


def check_packed(path,row):
    data=path.read_bytes()
    check(len(data)==2000000 and hashlib.sha256(data).hexdigest()==row['packed'],'packed signature')
    codes=array('H',data)
    if sys.byteorder!='little':
        codes.byteswap()
    totals=Counter()
    for code,n in Counter(codes).items():
        hits,recovered=code&15,(code>>4)&15
        parity,extra,winner=(code>>8)&3,(code>>10)&3,code>>12
        check(not hits&recovered and recovered.bit_count()<=parity<=2 and extra<=parity
              and winner<4+parity and not recovered&(1<<winner),'invalid response')
        totals.update(dict(parity=n*parity,extra=n*extra,hits=n*hits.bit_count(),
                           reconstructed=n*recovered.bit_count(),decode=n*bool(recovered)))
    check(all(totals[key]==row[key] for key in ('parity','extra','hits','reconstructed','decode')),
          'packed counts')


def verify(root, lock=None, bank=None):
    root=Path(root)
    scene,control,seed,seq=(root/'input.txt').read_text().strip().split(',')
    check(re.fullmatch('[a-f0-9]{64}',seq),'input hash')
    allowed={(p,k,r,'none') for p in LIMITS for k,grid in GRID.items() for r in grid}
    moves={'none':0}
    champion={}
    if lock:
        selected=read(Path(lock))
        check(len(selected)==16 and {(r['profile'],r['family']) for r in selected}==
              {(p,k) for p in LIMITS for k in GRID},'family lock')
        expected=set()
        for r in selected:
            p,k,a=r['profile'],r['family'],r['rule']
            check((p,k,a,'none') in allowed and r['winner'] in ('0','1'),'rule')
            if r['winner']=='1':
                check(p not in champion,'two winners')
                champion[p]=a
                expected.update((p,k,a,j) for j in PLANS)
            else:
                expected.add((p,k,a,'none'))
        check(set(champion)==set(LIMITS),'winners')
        allowed=expected
        original=read(Path(bank)/'candidates.csv')
        moves={r['id']:int(r['moves']) for r in original}
        check(len(original)==25 and set(moves)==set(PLANS),'plan inventory')
        actions=Counter(r['id'] for r in read(Path(bank)/'plans.csv'))
        check(all(actions[j]==m for j,m in moves.items()) and not actions.keys()-moves.keys(),'move counts')
    runs={}
    for r in read(root/'metrics.csv'):
        p,k,a,j=(r[x] for x in ('profile','family','rule','id'))
        check((p,k,a,j) in allowed and (p,a,j) not in runs,'unexpected run')
        for name in ['moves']+COSTS:
            r[name]=int(r[name])
        for name in ['p95_ms','p99_ms']:
            r[name]=float(r[name])
        check(r['moves']==moves[j] and math.isfinite(r['p99_ms']) and 0<=r['p95_ms']<=r['p99_ms']
              and r['p99_ms']>0 and all(re.fullmatch('[a-f0-9]{64}',r[x]) for x in ('sha256','packed')),
              'metrics')
        runs[p,a,j]=r
    check(len(runs)==len(allowed),'run coverage')
    windows=defaultdict(list)
    for r in read(root/'windows.csv'):
        key=r['profile'],r['rule'],r['id']
        check(key in runs and int(r['bin'])==len(windows[key]),'bin identity')
        v={x:int(r[x]) for x in COSTS}
        cache='cache' in r['rule']
        check(min(v.values())>=0 and v['data']+v['parity']==40000-v['hits']+v['extra']<=LIMITS[key[0]]//100
              and v['extra']<=v['parity']<=20000 and v['decode']<=v['reconstructed']<=min(2*v['decode'],v['parity'])
              and v['peak']<=256 and v['occupancy']<=10000*v['peak']
              and v['fills']==(v['reconstructed'] if cache else 0)
              and (cache or v['peak']==v['hits']==0),'bin accounting')
        windows[key].append(v)
    for key,r in runs.items():
        parts=windows[key]
        check(len(parts)==100 and all((max if x=='peak' else sum)(v[x] for v in parts)==r[x] for x in COSTS),
              'window totals')
        r['blocks']=r['data']+r['parity']+2*r['moves']
    proofs=read(root/'proof.csv')
    retained=set()
    check([(r['profile'],r['budget']) for r in proofs]==
          ([(p,b) for p in LIMITS for b in BUDGETS] if lock else []),'proof coverage')
    for r in proofs:
        p,b,a=r['profile'],r['budget'],r['rule']
        check(a==champion[p],'proof winner')
        ids=PLANS[:1+8*(1+BUDGETS.index(b))]
        candidates=[runs[p,a,j] for j in ids]
        feasible=[v for v in candidates if v['blocks']<=LIMITS[p]]
        base=candidates[0]
        speed=min(feasible,key=lambda v:(v['p99_ms'],v['blocks'],v['moves'],v['id']))
        cost=min((v for v in feasible if v['p99_ms']<=1.01*base['p99_ms']),
                 key=lambda v:(v['blocks'],v['decode'],v['fills'],v['p99_ms'],v['id']))
        check((speed['id'],cost['id'])==(r['speed'],r['cost']),'witness selection')
        for v in [base,speed,cost]:
            path=root/(p+'_'+v['id']+'.bin')
            if path not in retained:
                check_packed(path,v)
                retained.add(path)
        r['lower_ms']=float(r['lower_ms'])
        whole=int(r['whole'])
        parts=[int(r['part'+str(i)]) for i in range(5)]
        check(0<=whole<=1000000 and all(0<=x<=200000 for x in parts)
              and 0<=r['lower_ms']<=min(v['p99_ms'] for v in candidates)
              and (r['lower_ms']==0 or max(whole,sum(parts))>=10001),'bound certificate')
        for key in ['blocks','decode','fills']:
            r[key+'_floor']=int(r[key+'_floor'])
            check(0<=r[key+'_floor']<=min(v[key] for v in candidates),'resource floor')
    check(set(root.glob('*.bin'))==retained,'packed coverage')
    return dict(case=[scene,control,int(seed)],input_sha256=seq,metrics=list(runs.values()),proof=proofs)


if __name__=='__main__':
    if len(sys.argv) not in (2,4):
        raise SystemExit('verify.py directory [lock.csv oracle_directory]')
    data=verify(*sys.argv[1:])
    print('Verified',data['case'],len(data['metrics']),'runs',len(data['proof']),'proofs')
