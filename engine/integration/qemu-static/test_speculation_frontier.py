"""Rebuild Scheduler consumers and verify speculative ingress invalidation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
import shutil
from pathlib import Path
import subprocess
from native_packet_sdk import sha, save, environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_causal_inputs import decode_trace


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','checkpoint','fence','causal','vs','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--reuse-objects',type=Path)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native)
    prior=json.loads(a.fence.read_text(encoding='utf-8'));causal=json.loads(a.causal.read_text(encoding='utf-8'))
    checkpoint=json.loads(a.checkpoint.read_text(encoding='utf-8'))
    assert prior['passed'] and prior['functionalProcesses']==76 and causal['passed'] and causal['functionalProcesses']==72
    for r in (prior,causal,checkpoint):
        for group in ('generated','artifacts'):
            for f,h in r[group].items():assert sha(f)==h,f
    project=Path(__file__).resolve().parents[3]
    sources=dict(scheduler=project/'core/src/simulation/Scheduler.cpp',
        session=project/'core/src/mcu/lqemu/CheckedCpuSession.cpp',service=project/'core/src/mcu/lqemu/CheckedCpuService.cpp',
        frontier=project/'core/test/core/simulation/SchedulerSpeculationFrontierTest.cpp',
        interrupt=project/'core/test/core/simulation/SchedulerSpeculationInterruptTest.cpp',
        poll=project/'core/test/core/simulation/SchedulerSpeculationPollTest.cpp',
        access=project/'core/test/core/simulation/SchedulerSpeculationAccessTest.cpp',
        accessnative=project/'engine/tests/core_checked_access_reservation.cpp',
        retention=project/'core/test/core/simulation/SchedulerOwnerRetentionTest.cpp',
        fence=project/'engine/tests/core_checked_scheduler_checkpoint.cpp',causal=project/'engine/tests/core_checked_causal_inputs.cpp')
    dll=a.checkpoint.resolve().parent/'normal/checkpoint-api.dll';assert sha(dll)==checkpoint['artifacts'][str(dll)]
    descriptor=next(Path(f) for f in checkpoint['inputs'] if f.endswith('.lqchip'));assert sha(descriptor)==checkpoint['inputs'][str(descriptor)]
    inputs={str(f.resolve()):sha(f) for f in [a.native,a.checkpoint,a.fence,a.causal,Path(__file__),
        project/'engine/integration/qemu-static/test_causal_inputs.py',dll,descriptor,*sources.values()]}
    artifacts,generated,closures,reused,commands={},{},{},{},[]
    for source in [*sources.values(),project/'core/src/simulation/Scheduler.hpp',Path(__file__).resolve()]:
        copy=out/'source'/source.relative_to(project);copy.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(source,copy)
    cache=None
    if a.reuse_objects:
        cache=json.loads(a.reuse_objects.read_text(encoding='utf-8'));assert cache['passed'] and cache['coreObjectsReusedPerCompiler']==0
        inputs[str(a.reuse_objects.resolve())]=sha(a.reuse_objects)
        for group in ('generated','artifacts'):
            for f,h in cache[group].items():assert sha(f)==h,f
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'

    def run(name,cmd,run_env=env,negative=False):
        cmd=list(map(str,cmd));r=subprocess.run(cmd,cwd=out,env=run_env,capture_output=True,timeout=180)
        log=out/(name+'.log');log.write_bytes(r.stdout+r.stderr);artifacts[str(log)]=sha(log)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)))
        assert r.returncode==(1 if negative else 0),(name,r.returncode,log)
        return (r.stdout+r.stderr).decode('utf-8',errors='replace')

    batch=a.vs/'VC/Auxiliary/Build/vcvarsall.bat';inputs[str(batch.resolve())]=sha(batch)
    script=out/'msvc-env.cmd';script.write_text('@echo off\ncall "'+str(batch)+'" amd64 >nul\nif errorlevel 1 exit /b %errorlevel%\nset\n',encoding='utf-8')
    generated[str(script)]=sha(script)
    r=subprocess.run([str(Path(os.environ['SystemRoot'])/'System32/cmd.exe'),'/d','/c',str(script)],capture_output=True,timeout=60);assert not r.returncode
    values=dict(line.split('=',1) for line in r.stdout.decode(errors='replace').splitlines() if '=' in line and not line.startswith('='))
    msvc_env=dict(env)
    for key in ('PATH','INCLUDE','LIB','LIBPATH','VCToolsInstallDir'):msvc_env[key]=next(v for k,v in values.items() if k.upper()==key.upper())
    msvc_env['VSLANG']='1033'
    gcc=Path(native['sdkRoot'])/'bin/g++.exe';msvc=Path(msvc_env['VCToolsInstallDir'])/'bin/Hostx64/x64/cl.exe'
    for f in (gcc,msvc):
        assert sha(f)==prior['inputs'][str(f)];inputs[str(f)]=sha(f)
    includes=[project/'core/src',project/'engine/cpu/include'];executables={};objects={}
    for label,compiler,run_env in (('gcc',gcc,env),('msvc',msvc,msvc_env)):
        folder=out/label;folder.mkdir();objects[label]={}
        for kind,source in sources.items():
            obj=folder/(kind+'.obj');dep=folder/(kind+'.deps')
            if label=='gcc':
                cmd=[compiler,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-cast-function-type','-Wno-misleading-indentation',
                     '-Wno-volatile','-Wno-unused-but-set-variable',*['-I'+str(f) for f in includes],'-MD','-MT','lqemu','-MF',dep,'-c',source,'-o',obj]
            else:
                cmd=[compiler,'/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS',
                     *['/I'+str(f) for f in includes],'/sourceDependencies',dep,'/c',source,'/Fo'+str(obj)]
            cached=False
            if cache:
                previous=a.reuse_objects.resolve().parent
                old_obj=previous/label/(kind+'.obj');old_dep=previous/label/(kind+'.deps')
                row=next((r for r in cache['commands'] if r['name']=='compile-'+label+'-'+kind),None)
                if row and sha(old_obj)==cache['artifacts'][str(old_obj)] and sha(old_dep)==cache['generated'][str(old_dep)]:
                    old_deps=dependencies(old_dep.read_bytes(),previous) if label=='gcc' else [Path(f) for f in json.loads(old_dep.read_text(encoding='utf-8-sig'))['Data']['Includes']]+[source]
                    same_command=[str(v).replace(str(previous),str(out)) for v in row['command']]==list(map(str,cmd))
                    if same_command and all(sha(f)==cache['closures'].get(str(f.resolve())) for f in old_deps):
                        obj,dep=old_obj,old_dep;reused[str(obj)]=sha(obj);cached=True
            if not cached:run('compile-'+label+'-'+kind,cmd,run_env)
            deps=dependencies(dep.read_bytes(),out) if label=='gcc' else [Path(f) for f in json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes']]+[source]
            for f in deps:closures[str(f.resolve())]=sha(f)
            generated[str(dep)]=sha(dep);artifacts[str(obj)]=sha(obj);objects[label][kind]=obj
            if kind in ('scheduler','session','service'):continue
            exe=folder/(kind+'.exe');linked=[objects[label]['scheduler'],obj]+([objects[label]['session'],objects[label]['service']] if kind in ('fence','causal','accessnative') else [])
            flags=[*(['-municode'] if kind in ('fence','causal','accessnative') else []),'-static-libgcc','-static-libstdc++',*linked,'-o',exe] if label=='gcc' else ['/nologo',*linked,'/Fe'+str(exe)]
            run('link-'+label+'-'+kind,[compiler,*flags],run_env);artifacts[str(exe)]=sha(exe);executables[label,kind]=exe
    for label in ('gcc','msvc'):
        body=run('frontier-'+label,[executables[label,'frontier']]);assert 'Scheduler speculation frontier passed: scenarios=16' in body
        body=run('retention-'+label,[executables[label,'retention']]);assert 'Scheduler resident owner: identity=stable' in body
        body=run('interrupt-'+label,[executables[label,'interrupt']]);assert 'Scheduler speculation interrupt passed:' in body
        body=run('poll-unit-'+label,[executables[label,'poll']]);assert 'Scheduler speculation poll passed: scenarios=11 nativeCalls=0' in body
        body=run('access-unit-'+label,[executables[label,'access']]);assert 'Scheduler speculation access passed: scenarios=10 speculativeReads=0' in body
    for hz in (12000000,16000000,168000000):
        for label in ('gcc','msvc'):
            for mode in ('reader','writer','try','failure'):
                body=run('access-native-'+label+'-'+str(hz)+'-'+mode,[executables[label,'accessnative'],dll,descriptor,hz,mode])
                assert 'Native access reservation passed:' in body and 'RAM=128KiB registers=16 exactClock=1 MMIO=0' in body and 'quarantined' not in body
    observations=[]
    for hz in (12000000,16000000,168000000):
        traces=[];states=[]
        for label in ('gcc','msvc'):
            for mode in ('baseline','probe','cancel'):
                trace=out/(label+'-'+str(hz)+'-'+mode+'.trace')
                body=run('causal-'+label+'-'+str(hz)+'-'+mode,[executables[label,'causal'],dll,descriptor,hz,mode,trace])
                assert 'Causal input replay passed' in body and 'quarantined' not in body and 'pending=0' in body
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('causalInputs=')))
                previous=next(r for r in causal['observations'] if (r['compiler'],r['hz'],r['mode'])==(label,hz,mode))
                previous_trace=a.causal.resolve().parent/trace.name
                assert state==previous['state'] and sha(trace)==previous['traceSha256'] and trace.read_bytes()==previous_trace.read_bytes()
                data=trace.read_bytes();decoded=decode_trace(data,hz);traces.append(data);states.append(state);artifacts[str(trace)]=sha(trace)
                if label=='gcc' and mode=='baseline':
                    text=out/('decoded-trace-'+str(hz)+'.json');save(text,decoded);artifacts[str(text)]=sha(text)
                observations.append(dict(compiler=label,hz=hz,mode=mode,state=state,traceSha256=sha(trace),priorTraceEqual=True))
        assert all(t==traces[0] for t in traces) and all(s==states[0] for s in states)
    preemptions=[]
    for hz in (12000000,16000000,168000000):
        traces=[];states=[]
        for label in ('gcc','msvc'):
            for mode in ('preempt-baseline','preempt'):
                trace=out/(label+'-'+str(hz)+'-'+mode+'.trace')
                body=run('preempt-'+label+'-'+str(hz)+'-'+mode,[executables[label,'causal'],dll,descriptor,hz,mode,trace])
                assert 'Causal input replay passed; weak exit requester retired' in body and 'quarantined' not in body and 'pending=0' in body
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('causalInputs=')))
                assert state['cycles']==401 and state['irqCount']==2 and not state['systickCount']
                data=trace.read_bytes();decode_trace(data,hz);traces.append(data);states.append(state);artifacts[str(trace)]=sha(trace)
                evidence=None
                if mode=='preempt':
                    evidence=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('preemptionEvidence=')))
                    assert 0<evidence['privateCycles']<evidence['limit']==64000000 and evidence['interruptCalls']==1
                    assert evidence['nativeExit'] and evidence['requestInsideCall']
                preemptions.append(dict(compiler=label,hz=hz,mode=mode,state=state,traceSha256=sha(trace),evidence=evidence))
        assert all(t==traces[0] for t in traces) and all(s==states[0] for s in states)
    polling=[]
    for hz in (12000000,16000000,168000000):
        traces=[];states=[]
        for label in ('gcc','msvc'):
            for mode in ('poll-baseline','poll-command','poll-dirty','poll-pause','poll-artifact','poll-limit','poll-unlocked'):
                trace=out/(label+'-'+str(hz)+'-'+mode+'.trace')
                body=run('poll-native-'+label+'-'+str(hz)+'-'+mode,[executables[label,'causal'],dll,descriptor,hz,mode,trace])
                assert 'Causal input replay passed; weak exit requester retired' in body and 'quarantined' not in body and 'pending=0' in body
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('causalInputs=')))
                assert state['cycles']==401 and state['irqCount']==2 and not state['systickCount']
                data=trace.read_bytes();decode_trace(data,hz);traces.append(data);states.append(state);artifacts[str(trace)]=sha(trace)
                evidence=None
                if mode!='poll-baseline':
                    evidence=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('pollEvidence=')))
                    assert 0<evidence['privateCycles']<evidence['limit']==64000000 and not evidence['nativeInterruptCalls']
                    assert evidence['cancelledUnderCoreLock'] and 0<=evidence['privateCycles']-evidence['publishedAtCancel']<=evidence['quantum']==1024
                polling.append(dict(compiler=label,hz=hz,mode=mode,state=state,traceSha256=sha(trace),evidence=evidence))
        assert all(t==traces[0] for t in traces) and all(s==states[0] for s in states)
    fence_observations=[]
    for hz in (12000000,16000000,168000000):
        states=[];rams=[]
        for label in ('gcc','msvc'):
            for mode in ('baseline','return','explicit','throw','retry','reenter','stop','reset','worker'):
                ram=out/('fence-'+label+'-'+str(hz)+'-'+mode+'.ram')
                body=run('fence-'+label+'-'+str(hz)+'-'+mode,[executables[label,'fence'],dll,descriptor,hz,mode,ram])
                assert 'Scheduler checkpoint fence passed:' in body and 'quarantined' not in body and 'pending=0' in body
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('schedulerCheckpointState=')))
                previous=next(r for r in prior['observations'] if (r['compiler'],r['hz'],r['mode'])==(label,hz,mode))
                assert state==previous['state'] and sha(ram)==previous['ramSha256']
                states.append(state);rams.append(ram.read_bytes());artifacts[str(ram)]=sha(ram)
                fence_observations.append(dict(compiler=label,hz=hz,mode=mode,state=state,ramSha256=sha(ram)))
        assert all(s==states[0] for s in states) and all(r==rams[0] for r in rams) and len(rams[0])==128*1024
    mutations=[];header=project/'core/src/simulation/Scheduler.hpp';body=sources['scheduler'].read_text(encoding='utf-8')
    for name,old,new,target,scenario in (
        ('omit-queue-validation','if (m_queueRevision != m_speculationQueueRevision)', 'if (false)','source','unlocked'),
        ('omit-work-generation','if (m_workGeneration.load(std::memory_order_acquire) != m_speculationWorkGeneration)', 'if (false)','source','pause-resume'),
        ('omit-interrupt-call','try { interrupt->callback(); }','try { (void)interrupt; }','source','interrupt'),
        ('omit-poll-publication','if (flag) flag->store(true,std::memory_order_release);','(void)flag;','source','poll')):
        folder=out/name;folder.mkdir();source=folder/'Scheduler.cpp';local_header=folder/'Scheduler.hpp'
        text=header.read_text(encoding='utf-8');assert (text if target=='header' else body).count(old)==1
        source.write_text(body.replace(old,new) if target=='source' else body,encoding='utf-8',newline='\n')
        local_header.write_text(text.replace(old,new) if target=='header' else text,encoding='utf-8',newline='\n')
        for f in (source,local_header):generated[str(f)]=sha(f)
        obj=folder/'Scheduler.obj';exe=folder/'mutant.exe'
        run('compile-'+name,[gcc,'-std=c++20','-O2','-Wno-volatile',*['-I'+str(f) for f in includes+[header.parent]],'-c',source,'-o',obj])
        unit=scenario if scenario in ('interrupt','poll') else 'frontier'
        run('link-'+name,[gcc,'-static-libgcc','-static-libstdc++',obj,objects['gcc'][unit],'-o',exe])
        artifacts[str(obj)]=sha(obj);artifacts[str(exe)]=sha(exe)
        result=run('mutation-'+name,[exe,scenario],negative=True);assert unit+' line' in result
        mutations.append(dict(name=name,scenario=scenario,detected=True))
    for name,old,new in (
        ('omit-blocking-access','if (m_speculationAccessReserved) const_cast<Scheduler*>(this)->admitSpeculationAccessLocked(lock,true);','if (false) const_cast<Scheduler*>(this)->admitSpeculationAccessLocked(lock,true);'),
        ('omit-try-access','if (m_speculationAccessReserved && !const_cast<Scheduler*>(this)->admitSpeculationAccessLocked(lock,false)) return std::nullopt;','if (false) return std::nullopt;')):
        folder=out/name;(folder/'simulation').mkdir(parents=True)
        source=folder/'simulation/Scheduler.cpp';local_header=folder/'simulation/Scheduler.hpp'
        text=header.read_text(encoding='utf-8');assert text.count(old)==1
        source.write_text(body,encoding='utf-8',newline='\n');local_header.write_text(text.replace(old,new),encoding='utf-8',newline='\n')
        for f in (source,local_header):generated[str(f)]=sha(f)
        exe=folder/'mutant.exe';run('compile-link-'+name,[gcc,'-std=c++20','-O2','-Wno-volatile',*['-I'+str(f) for f in [folder,*includes,header.parent]],
            source,sources['access'],'-static-libgcc','-static-libstdc++','-o',exe])
        artifacts[str(exe)]=sha(exe);result=run('mutation-'+name,[exe],negative=True);assert 'access line' in result
        mutations.append(dict(name=name,scenario='accepted-access',detected=True))
    for group in (inputs,generated,artifacts,closures,reused):
        for f,h in group.items():assert sha(f)==h,f
    for r in (prior,causal,checkpoint):
        for group in ('generated','artifacts'):
            for f,h in r[group].items():assert sha(f)==h,f
    verify(native)
    if cache:
        for group in ('generated','artifacts'):
            for f,h in cache[group].items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,reusedObjects=reused,commands=commands,
        observations=observations,preemptions=preemptions,polling=polling,fenceObservations=fence_observations,mutations=mutations,functionalProcesses=166,
        pollUnitProcesses=2,pollProcesses=42,pollScenariosPerCompiler=11,
        interruptProcesses=2,preemptionProcesses=12,
        frontierProcesses=2,frontierScenariosPerCompiler=16,retentionProcesses=2,causalProcesses=18,fenceProcesses=54,mutationProcesses=6,
        accessUnitProcesses=2,accessNativeProcesses=24,acceptedAccessGateImplemented=True,
        byteExactTraces=True,priorCausalTracesEqual=True,coreObjectsRebuiltPerCompiler=len(sources)-len(reused)//2,coreObjectsReusedPerCompiler=len(reused)//2,
        compilerJobs=1,nativeRebuild=False,providerPromoted=False,atomicAcceptanceImplemented=False,
        continuousBatchReservationImplemented=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=166,compilers=['gcc','msvc'])))


if __name__=='__main__':main()
