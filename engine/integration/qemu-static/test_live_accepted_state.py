"""Check every cached observation and recover before late managed ingress.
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
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());build=read(a.build);campaign=read(a.campaign);native=read(a.native)
    assert build['passed'] and build['acceptedStateExperiment'] and campaign['passed'] and native['passed'];protected={}
    for report in (build,campaign):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    for variant in ('fast','corrupt-pc','stale-revision'):verify(read(a.native.parent/variant/'report.json'))
    baseline=next(x for x in campaign['functional'] if x['backend']=='exclusive')['reference']
    expected=read(baseline['command'][-1]);expectedTrace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    a.output.mkdir(parents=True,exist_ok=False);commands=[];functional=[];controls=[];artifacts={}
    baseenv={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};baseenv.update(campaign['environment'])
    baseenv.update(LQEMU_TEST_VERIFY_ACCEPTED_STATE='1',LQEMU_TEST_VERIFY_LIVE_ACCOUNT='1')
    cases=[('fast',mode) for mode in ('none','zero','positive')]+[(name,'none') for name in ('corrupt-pc','stale-revision')]
    for variant,mode in cases:
        env=baseenv.copy()
        if mode!='none':env['LQEMU_TEST_MANAGED_LATE_INPUT']=mode
        name=variant+'-'+mode;state=a.output/(name+'-state.json');log=a.output/(name+'.log')
        cmd=[build['binaries']['traced'],native['providers'][variant],*baseline['command'][2:-1],str(state)]
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log),environment={k:v for k,v in env.items() if k.startswith(('LQEMU','LASECSIMUL_LQEMU'))}));save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert 'TCG contexts released' in body,(name,body[-2000:])
        if variant=='fast':
            assert not r.returncode,(name,body[-3000:]);assert read(state)==expected,name+' CPU/RAM/clock differed'
            assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==expectedTrace,name+' MMIO differed'
            counts=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('acceptedState=')))
            assert counts['pcHits']>10000 and counts['idleHits']>10000 and counts['cycleHits']>10000,counts
            if mode!='none':assert 'managedRecovery=' in body and 'managedLateInput=' in body
            functional.append(dict(name=name,completeStateAndMmioEqual=True,counts=counts));artifacts[str(state.resolve())]=sha(state)
        else:
            marker='accepted metadata differs from separate native queries' if variant=='corrupt-pc' else 'accepted metadata revision or phase invalid'
            assert not r.returncode and marker in body,(name,r.returncode,body[-3000:])
            assert read(state)==expected and [x for x in body.splitlines() if x.startswith('irqMmio=')]==expectedTrace
            counts=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('acceptedState=')));assert counts['rejected']==1
            controls.append(dict(name=name,detected=True,cleanShutdown=True,completeStateAndMmioEqual=True,fallbackToOriginalApi=True,returncode=r.returncode,marker=marker))
            artifacts[str(state.resolve())]=sha(state)
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,commands=commands,functional=functional,negativeControls=controls,protected=protected,artifacts=artifacts,
        inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.campaign,a.native)},functionalProcesses=3,negativeControlProcesses=2,
        cachedObservationsComparedToOriginalQueries=True,productionPromotion=False,throughputEvidence=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=3,negativeControls=2)))


if __name__=='__main__':main()
