"""Verify real native forward application and origin/cancellation refusals.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_context_retirement import verify
from test_service_api import sha,save


def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();native=read(root/'native-v3/report.json');clients=read(root/'clients-v4/report.json');assert native['passed'] and clients['passed']
    for name in native['providers']:verify(read(root/'native-v3'/name/'report.json'))
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(file.resolve()):sha(file) for file in (a.descriptor,Path(__file__),root/'native-v3/report.json',root/'clients-v4/report.json')}
    commands=[];artifacts={};functional=[];negative=[];env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_'))};env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,provider,hz,mode,variant,expected=0):
        state=out/(name+'.json');ram=out/(name+'.ram');log=out/(name+'.log');cmd=list(map(str,[clients['binaries']['retained'],native['providers'][provider],a.descriptor.resolve(),hz,mode,variant,state,ram]))
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=str(log),sha256=sha(log));commands.append(row);artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==expected,(name,body[-2200:])
        if expected:return body
        assert 'Retained block passed:' in body and 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        for file in (state,ram):artifacts[str(file)]=sha(file)
        return dict(state=read(state),ramSha256=sha(ram),stateFile=str(state),ramFile=str(ram))
    for hz in (12000000,16000000,168000000):
        for mode in ('alu','fpu','mmio','discard','exit'):
            rows={variant:run(str(hz)+'-'+mode+'-'+variant,'fast',hz,mode,variant) for variant in ('baseline','candidate')}
            assert rows['baseline']['state']==rows['candidate']['state']
            assert Path(rows['baseline']['ramFile']).read_bytes()==Path(rows['candidate']['ramFile']).read_bytes()
            functional.append(dict(hz=hz,mode=mode,**rows))
        for mode in ('ram','code','irq','reset','clock'):
            row=run(str(hz)+'-'+mode,'fast',hz,mode,'candidate');functional.append(dict(hz=hz,mode=mode,candidate=row,originChangeRefused=True))
    for provider,mode,marker in [('skip-time','alu','== -EAGAIN'),('skip-bytes','ram','== -EXDEV')]:
        body=run('negative-'+provider,provider,16000000,mode,'candidate',1)
        # Native guards are removed separately. Client expressions, not an
        # arbitrary abnormal exit, identify the expected refusal assertion.
        expected='==-EAGAIN' if provider=='skip-time' else '==-EXDEV'
        assert expected in body,(provider,body[-1600:]);negative.append(dict(name=provider,detected=True,marker=expected))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,functional=functional,negativeControls=negative,
        functionalProcesses=45,fullRamRegistersClockCompared=True,publicNativeSnapshotsCompared=True,rawWorkUnchangedByForwardApply=True,
        acceptedOriginVisibleAfterSeal=True,coreSchedulerIntegration=False,productionPromotion=False,irqThroughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=45,negativeControls=2,guestReplayDuringApply=False)))


if __name__=='__main__':main()
