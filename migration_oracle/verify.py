"""Standard-library checks of a single exported offline world."""
from collections import Counter, defaultdict
import csv
import math
from pathlib import Path
import struct
import sys

BUDGETS = {'low': (1,64), 'mid': (4,256), 'high': (16,1024)}
RECORD = struct.Struct('<IdBB')
N = 1_000_000


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def rows(path):
    with path.open(newline='') as f:
        return list(csv.DictReader(f))


def percentile(ordered, q):
    pos = q*(len(ordered)-1)
    i = int(pos)
    return ordered[i]+(pos-i)*(ordered[min(i+1,len(ordered)-1)]-ordered[i])


def verify_trace(path, metrics, stripes):
    check(path.stat().st_size == N*RECORD.size, 'raw length')
    raw = path.read_bytes()
    sequence = tuple(raw[i::14] for i in range(4))
    check(stripes is None or stripes == sequence, 'different request sequences')
    parity = decode = 0
    values = []
    for stripe, ms, p, d in RECORD.iter_unpack(raw):
        if stripe >= 5000 or d > p or p > 1 or not math.isfinite(ms) or ms < 0:
            raise ValueError('invalid raw observation')
        parity += p
        decode += d
        values.append(ms)
    values.sort()
    check((parity,decode)==(metrics['parity'],metrics['decode']), 'read cost mismatch')
    for q in (95,99):
        check(percentile(values,q/100) == metrics[f'p{q}_ms'], 'raw quantile mismatch')
    return sequence


def verify(folder):
    candidates = {}
    for r in rows(folder/'candidates.csv'):
        key = r.pop('id')
        check(key not in candidates, 'duplicate candidate')
        candidates[key] = {k:(float(v) if k.endswith('_ms') else int(v)) for k,v in r.items()}
    check(set(candidates)=={'none'}|{f'{b}_{i}' for b in BUDGETS for i in range(8)},
          'incomplete candidate set')
    plans = defaultdict(list)
    for r in rows(folder/'plans.csv'):
        key = r['id']
        b,sh,d = map(int,(r['bin'],r['shard'],r['target']))
        check(key in candidates and 0<=b<99 and 0<=sh<30000 and sh%6<4 and 0<=d<100,
              'action identity')
        check(int(r['source'])==sh%100 and int(r['generation'])==0, 'source generation')
        plans[key].append((b,sh,d))
    for key,c in candidates.items():
        actions = plans[key]
        cap,total = BUDGETS[key.split('_')[0]] if key!='none' else (0,0)
        check(len(actions)==c['moves']<=total and actions==sorted(actions),'round or action order')
        check(max(Counter(b for b,_,_ in actions).values(),default=0)<=cap, 'per-bin cap')
        check(max(Counter((b,s//6) for b,s,_ in actions).values(),default=0)<=2, 'stripe cap')
        seen = set()
        layout = {}
        for b,sh,d in actions:
            t = sh//6
            disks = layout.setdefault(t,[(6*t+j)%100 for j in range(6)])
            check(sh not in seen and d not in disks and d not in [(6*t+j)%100 for j in range(6)],
                  'witness violates distinct destinations or original target exclusion')
            seen.add(sh)
            disks[sh%6] = d
        check(0<=c['decode']<=c['parity']<=N and c['read_bytes']==(4*N+c['parity'])*4096
              and c['parity_bytes']==c['parity']*4096, 'read accounting')
        check(0<=c['pre_onset_or_never']<=len(actions) and c['repeat']==0 and
              c['payload_bytes']==c['source_read_bytes']==c['target_write_bytes']==4096*len(actions)
              and c['migration_io_bytes']==8192*len(actions),'copy accounting')
        check(0<=c['p95_ms']<=c['p99_ms'] and math.isfinite(c['p99_ms']), 'invalid percentiles')
    base = candidates['none']
    stripes = verify_trace(folder/'none.bin', base, None)
    records = rows(folder/'summary.csv')
    check([r['budget'] for r in records]==list(BUDGETS),'budget coverage')
    ids = ['none']
    result = []
    for r in records:
        budget = r['budget']
        ids.extend(f'{budget}_{i}' for i in range(8))
        chosen = min(ids,key=lambda i:(candidates[i]['p99_ms'],len(plans[i]),plans[i]))
        check(chosen==r['id'], 'incorrect selection')
        c = candidates[chosen]
        verify_trace(folder/(budget+'.bin'),c,stripes)
        q0,qf,z = map(float,(r['baseline_ms'],r['feasible_ms'],r['lower_ms']))
        check(0<=z<=qf<=q0 and q0==base['p99_ms'] and qf==c['p99_ms'], 'invalid interval')
        achieved,upper,gap = map(float,(r['achieved'],r['upper'],r['gap']))
        check(achieved==1-qf/q0 and upper==1-z/q0 and gap==upper-achieved, 'endpoint arithmetic')
        need = N-math.floor(.99*(N-1))
        parts = [int(r[f'part{i}']) for i in range(5)]
        whole = int(r['whole'])
        check(int(r['required'])==need and all(0<=j<=N//5 for j in parts)
              and 0<=whole<=N and (z==0 or max(whole,sum(parts))>=need),'certificate arithmetic')
        result.append(dict(budget=budget,id=chosen,baseline_ms=q0,feasible_ms=qf,lower_ms=z,
                           achieved=achieved,upper=upper,gap=gap,saved_ms=q0-qf,
                           possible_ms=q0-z,**c,**{'baseline_'+k:v for k,v in base.items()}))
    return result


if __name__=='__main__':
    verify(Path(sys.argv[1]))
    print('Validated plans, four raw trajectories, costs, endpoints and certificate arithmetic.')
