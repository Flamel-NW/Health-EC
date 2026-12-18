#!/usr/bin/env python3
"""Standalone closed-loop migration simulator; standard library only."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import resource
import subprocess
import sys
import time
from f_detector import Detector, Sample


def signature(path):
    h=hashlib.sha256();size=0
    with Path(path).open('rb') as stream:
        for data in iter(lambda:stream.read(1024**2),b''):
            h.update(data);size+=len(data)
    return dict(sha256=h.hexdigest(),size=size)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--model',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--scene',choices=['realistic_2pct','overlap_4pct','stress_20pct'],required=True)
    p.add_argument('--control',choices=['native','healthy','benign_drift','transient','history_drift','correlated','hotspot_shift','mixed_adverse','target_degrades'],required=True)
    p.add_argument('--seed',type=int,required=True)
    p.add_argument('--stripes',type=int,default=5000);p.add_argument('--reads',type=int,default=1000000)
    p.add_argument('--strategy',choices=['no_migration','d12_budgeted','d2_a005_budgeted','d2_a010_budgeted','f_utility','d_utility','ungated_utility','f_hotness','f_utility_single','f_decision'],default='f_decision')
    p.add_argument('--lookback',type=int,choices=[1,3],default=3);p.add_argument('--tau',type=int,choices=[15,30],default=30)
    p.add_argument('--budget',choices=['low','mid','high'],default='mid')
    p.add_argument('--history-window',type=int,choices=[8,16],default=8);p.add_argument('--source-ratio',type=float,choices=[1.5,2.0],default=2.0)
    p.add_argument('--ablation',default='none');p.add_argument('--component-trace',type=int,choices=[0,1],default=0)
    a=p.parse_args()
    if a.out.exists():raise ValueError('output already exists: '+str(a.out))
    if a.model.stat().st_size>2*1024**2:raise ValueError('bounded exported model required')
    exported=json.loads(a.model.read_text())
    if exported['schema']!='t4.2.frozen-native.v1' or exported['scene']!=a.scene:raise ValueError('model identity mismatch')
    detector=Detector(exported['model'])
    kernel=Path(__file__).resolve().parent/'migration_kernel'
    cmd=[str(kernel)]
    for key in ('scene','control','seed','stripes','reads','strategy','lookback','tau','budget','out','history_window','source_ratio','ablation','component_trace'):cmd.extend(['--'+key.replace('_','-'),str(getattr(a,key))])
    start=time.monotonic();process=subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,bufsize=1)
    predictions=None
    try:
        for bin in range(100):
            marker=process.stdout.readline().strip()
            if marker!=f'BIN {bin}':raise ValueError('kernel bin mismatch: '+marker)
            if predictions is None:predictions=gzip.open(a.out/'predictions.jsonl.gz','wt')
            samples=[]
            for disk in range(100):
                row=process.stdout.readline().split()
                if len(row)!=3 or int(row[0])!=disk:raise ValueError('kernel observation mismatch')
                count=int(row[1]);samples.append(Sample(disk,bin,count,float(row[2]) if count else None))
            flags=detector.update(samples)
            response=[f'FLAGS {bin}\n']
            for sample,flag in zip(samples,flags,strict=True):
                predictions.write(json.dumps(dict(disk=sample.disk,bin=bin,count=sample.count,latency=sample.latency,**flag),allow_nan=False,separators=(',',':'))+'\n')
                response.append(f"{sample.disk} {int(flag['status']=='ready')} {flag['confirmed']} {flag['ood']} {flag['signal']:.17g}\n")
            process.stdin.write(''.join(response));process.stdin.flush()
        if process.stdout.readline().strip()!='DONE':raise ValueError('kernel did not finish')
        process.stdin.close();stderr=process.stderr.read();code=process.wait(timeout=30)
        if code:raise RuntimeError(f'kernel exit {code}: {stderr}')
    except BaseException:
        process.kill();process.wait()
        error=process.stderr.read()
        if error:print(error,file=sys.stderr)
        raise
    finally:
        if predictions is not None:predictions.close()
    (a.out/'decision_config.json').write_text(json.dumps(dict(history_window=a.history_window,source_ratio=a.source_ratio,ablation=a.ablation,component_trace=a.component_trace),sort_keys=True)+'\n')
    resources=dict(elapsed_seconds=time.monotonic()-start,driver_peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,kernel_peak_rss_kib=resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss)
    raw_files={}
    for path in sorted(a.out.iterdir()):
        if path.suffix in ('.bin','.csv'):
            original=signature(path)
            target=path.with_name(path.name+'.gz')
            with path.open('rb') as src,gzip.open(target,'wb',compresslevel=6) as dst:
                for chunk in iter(lambda:src.read(1024**2),b''):dst.write(chunk)
            h=hashlib.sha256();size=0
            with gzip.open(target,'rb') as stream:
                for chunk in iter(lambda:stream.read(1024**2),b''):h.update(chunk);size+=len(chunk)
            if dict(sha256=h.hexdigest(),size=size)!=original:raise ValueError('gzip roundtrip mismatch')
            raw_files[path.name]=dict(raw=original,gzip=signature(target));path.unlink()
    (a.out/'resources.json').write_text(json.dumps(resources,indent=2)+'\n')
    manifest=dict(schema='t4.3.production.v1',command=cmd,model=signature(a.model),model_source=exported['source'],engineering_fixture=exported.get('engineering_fixture',False),raw_files=raw_files,files={f.name:signature(f) for f in sorted(a.out.iterdir()) if f.is_file()},entry_sources={f.name:signature(f) for f in (Path(__file__),Path(__file__).with_name('f_detector.py'),kernel)})
    (a.out/'production.json').write_text(json.dumps(manifest,indent=2)+'\n')
    print(json.dumps(dict(output=str(a.out),**resources)))

if __name__=='__main__':main()
