"""Compare diagnostic snapshots and report unit PCs/sampled nested phase costs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','campaign','native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text())
    build=read(a.build);campaign=read(a.campaign);native=read(a.native);verify(native)
    assert build['passed'] and build['sampledManagedHotPath'] and not build['throughputEvidence']
    assert campaign['passed'];baseline=next(x for x in campaign['functional'] if x['backend']=='exclusive')['reference']
    expected=read(baseline['command'][-1]);expectedTrace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    protected={}
    for report in (build,campaign):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    a.output.mkdir(parents=True,exist_ok=False);commands=[];results=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(campaign['environment'])
    for index in range(3):
        trace=index==0;state=a.output/'state.json';log=a.output/(str(index)+'.log')
        cmd=[build['binaries']['traced' if trace else 'benchmark'],native['provider'],*baseline['command'][2:-1]]
        if trace:cmd.append(str(state))
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=str(index),command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert not r.returncode,(index,body[-2000:])
        if trace:
            assert read(state)==expected
            assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==expectedTrace
        profiles=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('managedHotProfile=')]
        empty=[x for x in profiles if not x['phases']['pump']['calls']]
        assert all(not x['pcs'] and not x['futures'] and all(not p['calls'] for p in x['phases'].values()) for x in empty)
        profiles=[x for x in profiles if x['phases']['pump']['calls']]
        assert len(profiles)==1;profile=profiles[0];assert profile['stride']==67
        normal=sum(x['normal'] for x in profile['pcs']);assert normal>0
        for phase in profile['phases'].values():
            assert phase['calls']>=phase['samples']>0;phase['sampleMeanNs']=phase['sampleNs']/phase['samples']
        results.append(dict(process=index,traced=trace,normalUnits=normal,profile=profile))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(x.resolve()):sha(x) for x in (Path(__file__),a.build,a.campaign,a.native)},
        protected=protected,commands=commands,results=results,fullRamRegistersClockAndMmioEqual=True,
        diagnosticExtraNormalPcQuery=True,nestedPhaseTimesNotAdditive=True,throughputEvidence=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,results=results[1:])))


if __name__=='__main__':main()
