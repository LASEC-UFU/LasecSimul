"""Differential late Scheduler inputs and FIFO observations on real TCG.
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
    a=p.parse_args();root=a.experiment.resolve();native=read(root/'native-v2/report.json');clients=read(root/'clients-v3/report.json')
    assert native['passed'] and clients['passed']
    for name in native['providers']:verify(read(root/'native-v2'/name/'report.json'))
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};functional=[];negative=[]
    inputs={str(file.resolve()):sha(file) for file in (a.descriptor,Path(__file__),root/'native-v2/report.json',root/'clients-v3/report.json')}
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_'))};env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,provider,hz,kind,timing,variant,expected=0):
        trace=out/(name+'.trace');state=out/(name+'.json');log=out/(name+'.log')
        command=list(map(str,[clients['binaries']['ingress'],native['providers'][provider],a.descriptor.resolve(),hz,kind,timing,variant,trace,state]))
        with log.open('wb') as stream:process=subprocess.run(command,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=60)
        commands.append(dict(name=name,command=command,returncode=process.returncode,expected=expected,log=str(log),sha256=sha(log)));artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert process.returncode==expected,(name,body[-3000:])
        if expected:return body
        assert 'Live ingress passed:' in body and 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        for file in (trace,state):artifacts[str(file)]=sha(file)
        value=read(state);assert value['passed'] and value['done']==96 and value['inputs']==value['observers']==1
        return dict(trace=str(trace),traceSha256=sha(trace),stateFile=str(state),state=value)
    for hz in (12000000,16000000,168000000):
        for kind in ('dma','irq','observe'):
            for timing in ('origin','early','between','tie'):
                prefix=str(hz)+'-'+kind+'-'+timing
                rows={variant:run(prefix+'-'+variant,'fast',hz,kind,timing,variant) for variant in ('baseline','candidate')}
                assert rows['baseline']['state']==rows['candidate']['state']
                assert Path(rows['baseline']['trace']).read_bytes()==Path(rows['candidate']['trace']).read_bytes(),prefix
                functional.append(dict(hz=hz,kind=kind,timing=timing,**rows));save(out/'functional.json',functional)
    for provider,marker in [('skip-replay','out.end_cycles==startCycles+expected'),('skip-sync','accepted==privateRam')]:
        body=run('negative-'+provider,provider,16000000,'dma','early','candidate',1)
        assert marker in body,(provider,body[-2000:]);negative.append(dict(name=provider,detected=True,marker=marker))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,functional=functional,negativeControls=negative,
        functionalProcesses=72,realCoreScheduler=True,lateInputAfterPrivateExecution=True,fullRamRegistersClockSnapshotTraceCompared=True,
        fifoInputsBeforeTiedCpu=True,versionedInputWrites=True,asynchronousProducerLease=False,productionPromotion=False,irqThroughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=72,negativeControls=2,lateInputRecovery=True)))


if __name__=='__main__':main()
