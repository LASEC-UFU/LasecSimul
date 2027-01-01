"""Same owner-domain binary with/without reusable absolute model deadlines.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from test_service_api import sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','reference','provider','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--pairs',type=int,default=7);a=p.parse_args();assert 1<=a.pairs<=11
    read=lambda f:json.loads(Path(f).read_text());build=read(a.build);reference=read(a.reference);protected={}
    for report in (build,reference):
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    baseline=next(row['candidate'] for row in reference['functional'] if row['backend']=='exclusive');expected=read(baseline['command'][-1])
    trace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};functional=[];measurements=[]
    baseenv={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};baseenv.update(reference['environment'])
    def run(name,cache,snapshot):
        env=baseenv.copy()
        if not cache:env['LQEMU_TEST_DOMAIN_NO_DEADLINE_CACHE']='1'
        state=a.output/(name+'-state.json');log=a.output/(name+'.log');cmd=[build['binaries']['domain'],str(a.provider.resolve()),*baseline['command'][2:4],'100','100','64','4',str(int(snapshot))]
        if snapshot:cmd.append(str(state))
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,cache=cache,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log));commands.append(row);save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert not r.returncode,(name,body[-2000:])
        metrics=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('ownerDomain=')));assert metrics['passed'] and metrics['interrupts']==10000 and metrics['deadlineCacheEnabled']==cache
        row.update(metrics)
        if snapshot:
            assert read(state)==expected and [x for x in body.splitlines() if x.startswith('irqMmio=')]==trace
            artifacts[str(state.resolve())]=sha(state)
        return row
    for cache in (False,True):functional.append(run('functional-'+str(int(cache)),cache,True))
    assert functional[1]['deadlineScansLifetime']<functional[0]['deadlineScansLifetime']
    for pair in range(a.pairs):
        for cache in ((False,True) if pair%2==0 else (True,False)):
            measurements.append(dict(pair=pair,**run(str(pair)+'-'+str(int(cache)),cache,False)));save(a.output/'measurements.json',measurements)
    ratios=[next(x['achievedFactor'] for x in measurements if x['pair']==i and x['cache'])/next(x['achievedFactor'] for x in measurements if x['pair']==i and not x['cache']) for i in range(a.pairs)]
    summary=dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(x['achievedFactor'] for x in measurements if x['cache']),
        baselineMedian=statistics.median(x['achievedFactor'] for x in measurements if not x['cache']))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.reference,a.provider)},
        protected=protected,artifacts=artifacts,commands=commands,functional=functional,measurements=measurements,statistics=summary,
        sameBinaryAndProvider=True,completeCpuRamClockAndMmioCompared=True,closedWorldExperiment=True,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=summary)))


if __name__=='__main__':main()
