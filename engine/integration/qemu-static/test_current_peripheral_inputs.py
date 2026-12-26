"""Exercise current STM32 peripheral barriers, deadlines and real Runtime ingress.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import struct
from test_service_api import ROOT, sha, save
from test_context_retirement import verify


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('client','native','descriptor','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--memory-input',action='store_true')
    parser.add_argument('--owned-memory',action='store_true')
    args=parser.parse_args()
    assert not args.owned_memory or args.memory_input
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
    if args.owned_memory:
        raw=bytearray(4096)
        for at,value in ((0,0x2001f000),(4,0x101),(0x100,0x4902205a),(0x104,0xbf306008),(0x108,0xbf00e7fe),(0x10c,0x20000040)):
            struct.pack_into('<I',raw,at,value)
        firmware=out/'owned-wfi.raw';firmware.write_bytes(raw);artifacts[str(firmware)]=sha(firmware)
        plan.extend([
            ('runtime-owned','normal','runtime-owned',0),('runtime-mixed','normal','runtime-mixed',0),
            ('runtime-file','normal','runtime-file',0),('loader','normal','loader',0),
            ('omit-owned-observation','omit-owned-observation','runtime-owned',1),
            ('accept-mixed-memory-ownership','accept-mixed-memory-ownership','runtime-mixed',1),
            ('bypass-session-owned-file','bypass-session-owned-file','runtime-file',1)])
    for name,binary,mode,expected in plan:
        command=[client['binaries'][binary],str(args.descriptor.resolve()),native['provider'],mode]
        if mode in ('runtime-file','loader'):command.append(str(firmware))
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
        elif name in ('publish-untracked-memory-owners','accept-mixed-memory-ownership'):assert 'window.inputs.unknown==2+2*dirty' in body
        elif name=='omit-owned-observation':assert 'privateDenied==1' in body
        elif name=='bypass-session-owned-file':assert 'window.inputs.unknown==1+2*dirty' in body
        elif name=='loader':assert re.search(r'Owned loader passed: maps=[1-9][0-9]* aliasesEqual=1 legacyEqual=1 rawViewsExposed=0 nativeCalls=0',body)
        else:
            number={'runtime-owned':1,'runtime-mixed':2,'runtime-file':3}[name]
            complete=name!='runtime-mixed'
            for dirty in (0,1):
                unknown=(1 if complete else 2)+2*dirty
                assert f'ownedMemoryMode={number},dirty={dirty},unknown={unknown},ownershipCovered={int(complete)}' in body
            assert 'Peripheral runtime passed: epochs=1 probes=2 automaticPublication=1 dirtyRefused=1 futureTimeAccepted=0' in body
            if name!='runtime-file':assert 'ownedObservations=privateDenied,foreignDenied,acceptedCopy,retiredCopy,inputIndependent' in body
    verify_client();verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,
        positiveProcesses=3+4*int(args.owned_memory),negativeControls=3+int(args.memory_input)+3*int(args.owned_memory),rawMutationCases=30,runtimeEpochs=1,runtimeProbes=2,
        nativeRamBytes=131072,nativeRegisters=17,exactClock=True,modelUnchanged=True,
        automaticPublication=True,dirtyInputsRefused=True,refusalDoesNotLatchFault=True,
        memoryControllerInputsPrepared=args.memory_input,otherMemoryOwnersUnknown=True,
        ownedMemoryStorageImplemented=args.owned_memory,ownedMemoryRuntimeEpochs=3 if args.owned_memory else 0,
        ownedMemoryRuntimeProbes=6 if args.owned_memory else 0,ownedMemoryMixedRefused=args.owned_memory,
        ownedMemoryPrivateReadsRefused=args.owned_memory,ownedMemoryForeignReadsRefused=args.owned_memory,
        ownedFileLoaderAliasesEqual=args.owned_memory,sessionFileStorageManaged=args.owned_memory,
        currentCoreObjectGraph=True,sdkPathRemoved=True,futureTimeAccepted=False))
    print(json.dumps(dict(passed=True,positiveProcesses=3+4*int(args.owned_memory),negativeControls=3+int(args.memory_input)+3*int(args.owned_memory),rawMutationCases=30,runtimeProbes=2)))


if __name__=='__main__':main()
