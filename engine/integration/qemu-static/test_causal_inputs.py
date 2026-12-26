"""Replay late IRQ/RAM producers across a private CPU rollback and Core FIFO.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import struct
from native_packet_sdk import sha, save, environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def decode_trace(data,hz):
    offset=0;rows=[];counts={};last_done=0;last_time=0
    divisor=math.gcd(1000000000000,hz);numerator=1000000000000//divisor;denominator=hz//divisor
    def read():
        nonlocal offset
        assert offset+8<=len(data)
        value=struct.unpack_from('<Q',data,offset)[0];offset+=8;return value
    def edge(n):return ((17+n)*1000000000+hz-1)//hz-(17*1000000000+hz-1)//hz
    while offset<len(data):
        record_offset=offset
        tag=read();counts[tag]=counts.get(tag,0)+1
        if tag==0x4d4d494f:
            time,cycle,value=read(),read(),read()
            assert value==counts[tag] and cycle in (17+last_done,18+last_done)
            row=dict(kind='mmio',coreNs=time,nativeCycle=cycle,value=value)
        elif tag in (0x495251,0x444d41):
            time,value=read(),read();n=(41,83)[counts[tag]-1]
            assert last_done==n-1 and time==edge(n) and value==(n if tag==0x495251 else n*17)
            row=dict(kind='irq' if tag==0x495251 else 'ram-write',coreNs=time,value=value)
        else:
            assert tag in (0x435055,0x5155494554,0x46494e414c)
            time,done,cycles,own,phase=read(),read(),read(),read(),read()
            regs=[read() for _ in range(16)];length=read();assert offset+length<=len(data)
            ram=data[offset:offset+length];offset+=length
            assert cycles==17+done and own==cycles*1000000000000//hz and phase==cycles*numerator%denominator
            if tag==0x435055:
                assert done==last_done+1 and length==80 and time==edge(done);last_done=done
            elif tag==0x5155494554:
                n=(41,83)[counts[tag]-1]
                assert done==last_done==n-1 and length==128*1024 and time==edge(n)
                assert struct.unpack_from('<I',ram,64)[0]==n*17
            else:assert done==last_done==384 and length==128*1024 and time==edge(384) and regs[3]==83*17
            row=dict(kind={0x435055:'cpu',0x5155494554:'quiet',0x46494e414c:'final'}[tag],coreNs=time,
                     done=done,cycles=cycles,ownPs=own,phase=phase,regs=regs,ramBytes=length,ramHeadHex=ram[:80].hex(),ramSha256=hashlib.sha256(ram).hexdigest())
        assert time>=last_time;last_time=time;row['offsetBytes']=record_offset;rows.append(row)
    assert counts=={0x435055:384,0x495251:2,0x444d41:2,0x5155494554:2,0x4d4d494f:2,0x46494e414c:1}
    for n in (41,83):
        group=[r['kind'] for r in rows if r['coreNs']==edge(n)]
        assert group[:3]==['irq','ram-write','quiet'] and group[-1]=='cpu',group
    return rows


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','checkpoint','fence','vs','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native)
    checkpoint=json.loads(a.checkpoint.read_text(encoding='utf-8'))
    fence=json.loads(a.fence.read_text(encoding='utf-8'))
    assert checkpoint['passed'] and checkpoint['functionalProcesses']==54
    assert fence['passed'] and fence['functionalProcesses']==76
    for r in (checkpoint,fence):
        for group in ('inputs','generated','artifacts','closures'):
            for f,h in r[group].items():assert sha(f)==h,f
    dll=a.checkpoint.resolve().parent/'normal/checkpoint-api.dll'
    assert sha(dll)==checkpoint['artifacts'][str(dll)]
    descriptor=next(Path(f) for f in checkpoint['inputs'] if f.endswith('.lqchip'))
    project=Path(__file__).resolve().parents[3];source=project/'engine/tests/core_checked_causal_inputs.cpp'
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.checkpoint,a.fence,dll,descriptor,source,Path(__file__))}
    artifacts,generated,closures,commands,reused={},{},{},[],{}
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'

    def run(name,cmd,run_env=env):
        cmd=list(map(str,cmd));r=subprocess.run(cmd,cwd=out,env=run_env,capture_output=True,timeout=180)
        log=out/(name+'.log');log.write_bytes(r.stdout+r.stderr);artifacts[str(log)]=sha(log)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        assert r.returncode==0,(name,r.returncode,log)
        return (r.stdout+r.stderr).decode('utf-8',errors='replace')

    batch=a.vs/'VC/Auxiliary/Build/vcvarsall.bat';inputs[str(batch.resolve())]=sha(batch)
    script=out/'msvc-env.cmd';script.write_text('@echo off\ncall "'+str(batch)+'" amd64 >nul\nif errorlevel 1 exit /b %errorlevel%\nset\n',encoding='utf-8')
    generated[str(script)]=sha(script)
    r=subprocess.run([str(Path(os.environ['SystemRoot'])/'System32/cmd.exe'),'/d','/c',str(script)],capture_output=True,timeout=60)
    assert r.returncode==0
    values=dict(line.split('=',1) for line in r.stdout.decode(errors='replace').splitlines() if '=' in line and not line.startswith('='))
    msvc_env=dict(env)
    for key in ('PATH','INCLUDE','LIB','LIBPATH','VCToolsInstallDir'):
        msvc_env[key]=next(v for k,v in values.items() if k.upper()==key.upper())
    msvc_env['VSLANG']='1033'
    gcc=Path(native['sdkRoot'])/'bin/g++.exe';msvc=Path(msvc_env['VCToolsInstallDir'])/'bin/Hostx64/x64/cl.exe'
    for f in (gcc,msvc):inputs[str(f)]=sha(f)
    includes=[project/'core/src',project/'engine/cpu/include'];executables={}
    for label,compiler,run_env in (('gcc',gcc,env),('msvc',msvc,msvc_env)):
        folder=out/label;folder.mkdir();obj=folder/'causal-inputs.obj';dep=folder/'causal-inputs.deps';exe=folder/'causal-inputs.exe'
        old=[]
        for n in ('CheckedCpuSession','CheckedCpuService','Scheduler'):
            f=a.fence.resolve().parent/label/(n+'.obj');assert sha(f)==fence['artifacts'][str(f)]
            reused[str(f)]=sha(f);old.append(f)
        if label=='gcc':
            cmd=[compiler,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation',
                 *['-I'+str(f) for f in includes],'-MD','-MT','lqemu','-MF',dep,'-c',source,'-o',obj]
        else:
            cmd=[compiler,'/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD',*['/I'+str(f) for f in includes],
                 '/sourceDependencies',dep,'/c',source,'/Fo'+str(obj)]
        run('compile-'+label,cmd,run_env)
        deps=dependencies(dep.read_bytes(),out) if label=='gcc' else [Path(f) for f in json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes']]+[source]
        for f in deps:closures[str(f.resolve())]=sha(f)
        generated[str(dep)]=sha(dep);artifacts[str(obj)]=sha(obj)
        flags=['-municode','-static-libgcc','-static-libstdc++',*old,obj,'-o',exe] if label=='gcc' else ['/nologo',*old,obj,'/Fe'+str(exe)]
        run('link-'+label,[compiler,*flags],run_env);artifacts[str(exe)]=sha(exe);executables[label]=exe
    observations=[];decoder_controls=[]
    for hz in (12000000,16000000,168000000):
        states=[];traces=[]
        for label,exe in executables.items():
            for mode in ('baseline','probe','cancel'):
                trace=out/(label+'-'+str(hz)+'-'+mode+'.trace')
                body=run('causal-'+label+'-'+str(hz)+'-'+mode,[exe,dll,descriptor,hz,mode,trace])
                assert 'Causal input replay passed' in body and 'quarantined' not in body
                assert 'RCU callbacks drained and thread joined; pending=0' in body
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('causalInputs=')))
                assert state['cycles']==401 and state['irqCount']==2 and state['mmio']==2 and state['producers']==4 and state['observers']==2
                data=trace.read_bytes();decoded=decode_trace(data,hz)
                states.append(state);traces.append(data);artifacts[str(trace)]=sha(trace)
                if label=='gcc' and mode=='baseline':
                    text=out/('decoded-trace-'+str(hz)+'.json');save(text,decoded);artifacts[str(text)]=sha(text)
                    irq=next(r['offsetBytes'] for r in decoded if r['kind']=='irq')
                    first=next(r['offsetBytes'] for r in decoded if r['kind']=='cpu')
                    quiet=next(r['offsetBytes'] for r in decoded if r['kind']=='quiet')
                    fifo=data[:irq]+data[irq+24:irq+48]+data[irq:irq+24]+data[irq+48:]
                    phase=bytearray(data);struct.pack_into('<Q',phase,first+40,struct.unpack_from('<Q',data,first+40)[0]+1)
                    memory=bytearray(data);struct.pack_into('<I',memory,quiet+184+64,0)
                    for name,broken in (('swap-irq-ram-fifo',fifo),('wrong-phase',phase),('lost-ram-producer',memory)):
                        caught=False
                        try:decode_trace(broken,hz)
                        except AssertionError:caught=True
                        assert caught,name;decoder_controls.append(dict(hz=hz,name=name,detected=True))
                observations.append(dict(compiler=label,hz=hz,mode=mode,state=state,traceSha256=sha(trace),traceBytes=trace.stat().st_size))
        assert all(s==states[0] for s in states) and all(t==traces[0] for t in traces)
    regressions=[]
    for row in fence['commands']:
        if not row['name'].startswith('fence-'):continue
        cmd=list(row['command']);cmd[-1]=str(out/('regression-'+row['name']+'.ram'))
        body=run('regression-'+row['name'],cmd);assert 'Scheduler checkpoint fence passed:' in body
        regressions.append(row['name'])
    assert len(regressions)==54
    for group in (inputs,generated,artifacts,closures,reused):
        for f,h in group.items():assert sha(f)==h,f
    for r in (checkpoint,fence):
        for group in ('inputs','generated','artifacts','closures'):
            for f,h in r[group].items():assert sha(f)==h,f
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,reusedObjects=reused,commands=commands,
        observations=observations,regressions=regressions,decoderControls=decoder_controls,functionalProcesses=72,causalProcesses=18,regressionProcesses=54,
        byteExactTraces=True,traceRecordsPerProcess=393,guestConsumesRamProducer=True,
        fullRamAtProducerObserversAndFinal=True,coreObjectsRebuiltPerCompiler=1,coreObjectsReusedPerCompiler=3,
        compilerJobs=1,nativeRebuild=False,providerPromoted=False,actualDmaPeripheralTested=False,
        continuousBatchReservationImplemented=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=72,compilers=['gcc','msvc'])))


if __name__=='__main__':main()
