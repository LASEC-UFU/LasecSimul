"""Compare PC/frequency/refusal/async-exit invalidation, detecting omitted epoch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','campaign','provider','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());build=read(a.build);campaign=read(a.campaign);assert build['passed'] and campaign['passed'];protected={}
    for report in (build,campaign):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    baseline=next(row['reference'] for row in campaign['functional'] if row['backend']=='exclusive')
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(campaign['environment']);env['LQEMU_TEST_VERIFY_ACCEPTED_STATE']='1'
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};states={};traces={};controls=[]
    for name in ('baseline','candidate','no-exit-epoch'):
        state=a.output/(name+'-state.json');log=a.output/(name+'.log');cmd=[build['binaries'][name],str(a.provider.resolve()),*baseline['command'][2:-1],str(state)]
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert not r.returncode,(name,body[-3000:])
        assert 'acceptedInvalidationProbe=pc,frequency,failed-mutation,async-exit' in body and 'TCG contexts released' in body
        states[name]=read(state);traces[name]=[x for x in body.splitlines() if x.startswith('irqMmio=')];artifacts[str(state.resolve())]=sha(state)
        if name=='no-exit-epoch':
            assert 'acceptedStateRejected=accepted metadata differs from separate native queries' in body
            counts=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('acceptedState=')));assert counts['rejected']==1
            controls.append(dict(name=name,detected=True,fallbackPreservedState=True,cleanShutdown=True))
        else:assert 'acceptedStateRejected=' not in body,name
    assert states['baseline']==states['candidate']==states['no-exit-epoch'],'complete CPU/RAM/clock state differed'
    assert traces['baseline'] and traces['baseline']==traces['candidate']==traces['no-exit-epoch'],'MMIO differed'
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.campaign,a.provider)},
        protected=protected,artifacts=artifacts,commands=commands,negativeControls=controls,functionalProcesses=2,negativeControlProcesses=1,
        pcMutation=True,sameFrequencyMutation=True,failedMutation=True,producerThreadExit=True,completeStateAndMmioEqual=True,
        productionPromotion=False,throughputEvidence=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=2,negativeControls=1)))


if __name__=='__main__':main()
