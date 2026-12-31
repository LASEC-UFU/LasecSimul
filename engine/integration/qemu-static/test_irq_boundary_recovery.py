"""Recover inside the newly certified IRQ prefix; detect a corrupt origin.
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
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());build=read(a.build);campaign=read(a.campaign)
    assert build['passed'] and build['wakeCatchupBoundaryFixed'] and campaign['passed']
    baseline=next(x for x in campaign['functional'] if x['backend']=='exclusive')['reference']
    expected=read(baseline['command'][-1]);expectedTrace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    assert all(expected[x]['fullSnapshotAvailable'] and len(expected[x]['fullSnapshotHex'])>576 for x in ('warmCpu','endCpu'))
    protected={}
    for report in (build,campaign):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    a.output.mkdir(parents=True,exist_ok=False);commands=[];functional=[];controls=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(campaign['environment'])
    env.update(LQEMU_TEST_MANAGED_LATE_INPUT='irq',LQEMU_TEST_VERIFY_LIVE_ACCOUNT='1')
    for name in ('fast','corrupt-origin'):
        path=a.native.parent/name/'report.json';native=read(path);verify(native);protected[str(path.resolve())]=sha(path)
        state=a.output/(name+'-state.json');log=a.output/(name+'.log')
        cmd=[build['binaries']['traced'],native['provider'],*baseline['command'][2:-1],str(state)]
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert not r.returncode,(name,body[-2000:]);actual=read(state)
        recovery=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('managedRecovery=')]
        inputs=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('managedLateInput=')]
        assert len(recovery)==len(inputs)==1 and recovery[0]['cycles']==1 and recovery[0]['atNs']==inputs[0]['atNs']
        assert 'irqBoundary=owned-aligned-str16,captured-after-restore' in body and 'TCG contexts released' in body
        assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==expectedTrace
        assert actual['warmRamHex']==expected['warmRamHex'] and actual['endRamHex']==expected['endRamHex']
        if name=='fast':
            assert actual==expected,'recovered IRQ prefix state differed'
            functional.append(dict(name=name,recovery=recovery[0],input=inputs[0],stateFile=str(state.resolve()),stateSha256=sha(state),fullStateAndTraceEqual=True))
        else:
            for phase in ('warmCpu','endCpu'):
                assert actual[phase]['regs'][7]==(expected[phase]['regs'][7]^1)
                assert all(actual[phase]['regs'][i]==expected[phase]['regs'][i] for i in range(17) if i!=7)
                assert actual[phase]['clock']==expected[phase]['clock'] and actual[phase]['fullSnapshotHex']!=expected[phase]['fullSnapshotHex']
            controls.append(dict(name=name,detected=True,reg7OriginCorruption=True,fullSnapshotMismatch=True,ramClockMmioPreserved=True,cleanShutdown=True,
                stateFile=str(state.resolve()),stateSha256=sha(state)))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,commands=commands,functional=functional,negativeControls=controls,
        inputs={str(x.resolve()):sha(x) for x in (Path(__file__),a.build,a.campaign,a.native)},protected=protected,
        recoveryInsideIrqEntryPrefix=True,materializedCycles=1,actualDmaControllerCertified=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=1,negativeControls=1)))


if __name__=='__main__':main()
