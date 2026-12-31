"""Exercise a late event in the actual private managed CheckedRuntime pilot.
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
    for name in ('build','campaign','native','control','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();build=json.loads(a.build.read_text());campaign=json.loads(a.campaign.read_text())
    assert build['passed'] and build['managedLiveFixture'] and campaign['passed']
    baseline=next(x for x in campaign['functional'] if x['backend']=='exclusive')['reference']
    expected=json.loads(Path(baseline['command'][-1]).read_text())
    expectedTrace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    protected={}
    control=json.loads(a.control.read_text());assert control['passed'] and control['recoveryBehaviorUnchanged']
    for report in (build,campaign,control):
        for file,digest in report['artifacts' if 'artifacts' in report else 'protected'].items():
            assert sha(file)==digest,file;protected[file]=digest
    a.output.mkdir(parents=True,exist_ok=False);commands=[];functional=[];controls=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))}
    env.update(campaign['environment']);env['LQEMU_TEST_VERIFY_LIVE_ACCOUNT']='1'
    for variant,mode in (('fast','zero'),('fast','positive'),('skip-replay','positive')):
        nativePath=a.native.parent/variant/'report.json';native=json.loads(nativePath.read_text());verify(native)
        protected[str(nativePath.resolve())]=sha(nativePath)
        name=variant+'-'+mode;state=a.output/(name+'-state.json');log=a.output/(name+'.log')
        cmd=[build['binaries']['traced'],native['provider'],*baseline['command'][2:-1],str(state)]
        if variant!='fast':cmd[0]=control['binary']
        env['LQEMU_TEST_MANAGED_LATE_INPUT']=mode
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log));commands.append(row);save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace')
        recovery=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('managedRecovery=')]
        inputs=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('managedLateInput=')]
        if variant!='fast':
            mismatches=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('managedPrefixMismatch=')]
            detected=r.returncode!=0 and not inputs and len(mismatches)==1 and mismatches[0]['actual']==0 and mismatches[0]['expected']>0
            assert detected,('missing positive replay was not identified',body[-2000:]);controls.append(dict(name=name,detected=True,returncode=r.returncode,mismatch=mismatches[0],inputActionPrevented=True));continue
        assert not r.returncode,(name,body[-2000:])
        assert len(recovery)==len(inputs)==1 and recovery[0]['atNs']==inputs[0]['atNs']
        assert recovery[0]['cycles']==0 if mode=='zero' else recovery[0]['cycles']>0
        assert inputs[0]['revision']>=3
        assert json.loads(state.read_text())==expected,name+' state differed'
        assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==expectedTrace,name+' MMIO differed'
        functional.append(dict(name=name,recovery=recovery[0],input=inputs[0],stateFile=str(state.resolve()),stateSha256=sha(state),ramRegistersClockAndMmioEqual=True))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,commands=commands,functional=functional,negativeControls=controls,
        inputs={str(x.resolve()):sha(x) for x in (Path(__file__),a.build,a.campaign,a.native,a.control)},protected=protected,
        managedRuntime=True,automaticPreEventRecovery=True,unchangedVersionedWriteAndInactiveIrq=True,
        actualDmaControllerCertified=False,asynchronousProducerLease=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=len(functional),negativeControls=len(controls))))


if __name__=='__main__':main()
