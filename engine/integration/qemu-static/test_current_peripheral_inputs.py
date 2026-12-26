"""Exercise current STM32 peripheral barriers, deadlines and real Runtime ingress.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
from test_service_api import ROOT, sha, save
from test_context_retirement import verify


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('client','native','descriptor','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--memory-input',action='store_true')
    args=parser.parse_args()
    client=json.loads(args.client.read_text(encoding='utf-8'))
    native=json.loads(args.native.read_text(encoding='utf-8'))
    assert client['passed'] and client['currentCoreObjectGraph']
    def verify_client():
        for group in ('inputs','protected','artifacts'):
            for file,digest in client[group].items():assert sha(file)==digest,file
    verify_client();verify(native)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.client,args.native,args.descriptor,Path(__file__))}
    commands=[];artifacts={}
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_','LQEMU_')):env.pop(key)
    windows=Path(os.environ['SystemRoot'])
    env['PATH']=';'.join(map(str,(Path(client['binaries']['normal']).parent,windows/'System32',windows)))
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    plan=[('raw','normal','raw',0),('native','normal','native',0),('runtime','normal','runtime',0),
          ('omit-peripheral-timer-guard','omit-peripheral-timer-guard','raw',1),
          ('extend-peripheral-deadline','extend-peripheral-deadline','raw',1),
          ('latch-peripheral-refusal','latch-peripheral-refusal','runtime-dirty',1)]
    if args.memory_input:plan.append(('publish-untracked-memory-owners','publish-untracked-memory-owners','runtime',1))
    for name,binary,mode,expected in plan:
        command=[client['binaries'][binary],str(args.descriptor.resolve()),native['provider'],mode]
        log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=45)
        commands.append(dict(name=name,command=command,returncode=result.returncode,log=str(log)))
        artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace')
        assert result.returncode==expected,(name,result.returncode,body[-2500:])
        if name=='raw':
            cases=re.findall(r'peripheralCase=([^,]+),denied=1,stateEqual=1',body)
            assert len(cases)==len(set(cases))==30
            assert 'Peripheral raw passed: cases=30 deadlineNs=10000 futureTimeAccepted=0' in body
        elif name=='native':
            assert 'Peripheral native passed: RAM=128KiB registers=17 exactClock=1 modelEqual=1 restores=1 futureTimeAccepted=0' in body
        elif name=='runtime':
            for dirty in (0,1):
                assert f'peripheralRuntime={dirty},denied=1,noFaultLatched=1,restores=1,globalWindowClosed=0' in body
            assert 'Peripheral runtime passed: epochs=1 probes=2 automaticPublication=1 dirtyRefused=1 futureTimeAccepted=0' in body
            if args.memory_input:
                for covered in (0,1):assert f'memoryControllerCovered={covered},otherOwnersUnknown=1,globalWindowClosed=0' in body
        elif name=='omit-peripheral-timer-guard':assert 'peripheral fixture line' in body and 'denied==1' in body
        elif name=='extend-peripheral-deadline':assert 'checkedPeripheralDeadline(0)==10000' in body
        elif name=='latch-peripheral-refusal':assert 'faultLogged=1' in body
        else:assert 'window.inputs.unknown==2+2*dirty' in body
    verify_client();verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,
        positiveProcesses=3,negativeControls=3+int(args.memory_input),rawMutationCases=30,runtimeEpochs=1,runtimeProbes=2,
        nativeRamBytes=131072,nativeRegisters=17,exactClock=True,modelUnchanged=True,
        automaticPublication=True,dirtyInputsRefused=True,refusalDoesNotLatchFault=True,
        memoryControllerInputsPrepared=args.memory_input,otherMemoryOwnersUnknown=True,
        currentCoreObjectGraph=True,sdkPathRemoved=True,futureTimeAccepted=False))
    print(json.dumps(dict(passed=True,positiveProcesses=3,negativeControls=3+int(args.memory_input),rawMutationCases=30,runtimeProbes=2)))


if __name__=='__main__':main()
