#!/usr/bin/env python3
"""Validate the R61 no-profiling staged-write A/B campaign."""
import hashlib, json, random, statistics
from pathlib import Path
ROOT=Path(__file__).resolve().parent
REPO=ROOT.parents[3]
data=json.loads((ROOT/'results.json').read_text(encoding='utf-8-sig'))
inputs=json.loads((ROOT/'inputs.json').read_text(encoding='utf-8-sig'))
rows=data['rows']
assert len(rows)==42 and len({r['pair'] for r in rows})==21
ratios=[]
for pair in range(1,22):
    group=[r for r in rows if r['pair']==pair]
    assert len(group)==2
    old=next(r for r in group if r['variant']=='base')
    new=next(r for r in group if r['variant']=='candidate')
    assert old['interrupts']==new['interrupts']==50_000
    assert old['wallSeconds']>0 and new['wallSeconds']>0
    ratios.append(new['factor']/old['factor'])
median=statistics.median(ratios)
rng=random.Random(61)
bootstrap=sorted(statistics.median(rng.choices(ratios,k=len(ratios))) for _ in range(50_000))
ci=[bootstrap[1_249],bootstrap[48_749]]
assert abs(median-data['pairedRatioMedian'])<1e-12
assert abs(ci[0]-0.9666451085025045)<1e-12 and abs(ci[1]-1.0126690067280892)<1e-12
for item in inputs['files']:
    path=REPO/item['path']
    assert hashlib.sha256(path.read_bytes()).hexdigest()==item['sha256'],str(path)
external=0
for item in inputs['externalFiles']:
    path=Path(item['path'])
    if path.is_file():
        assert hashlib.sha256(path.read_bytes()).hexdigest()==item['sha256'],str(path)
        external+=1
print(json.dumps({'passed':True,'pairs':21,'baselineMedian':data['baselineMedian'],
                  'candidateMedian':data['candidateMedian'],'pairedRatioMedian':median,
                  'gainPercent':(median-1)*100,'bootstrap95':ci,
                  'externalArtifactsRehashed':external},indent=2))
