"""Verify owner-scoped rollback fences with the real Scheduler and native CPU.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from native_packet_sdk import sha, save, environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','checkpoint','vs','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native)
    prior=json.loads(a.checkpoint.read_text(encoding='utf-8'));assert prior['passed'] and prior['functionalProcesses']==54
    for group in ('generated','artifacts','closures'):
        for f,h in prior[group].items():assert sha(f)==h,f
    dll=a.checkpoint.resolve().parent/'normal/checkpoint-api.dll'
    assert sha(dll)==prior['artifacts'][str(dll)]
    descriptor=next(Path(f) for f in prior['inputs'] if f.endswith('.lqchip'))
    assert sha(descriptor)==prior['inputs'][str(descriptor)]
    project=Path(__file__).resolve().parents[3]
    sources=[project/'core/src/mcu/lqemu'/f for f in ('CheckedCpuSession.cpp','CheckedCpuService.cpp')]
    sources += [project/'core/src/simulation/Scheduler.cpp',project/'engine/tests/core_checked_scheduler_checkpoint.cpp']
    inputs={str(f.resolve()):sha(f) for f in [a.native,a.checkpoint,Path(__file__),descriptor,dll]+sources}
    generated,artifacts,closures,commands={},{},{},[]
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'

    def run(name,cmd,run_env=env,success=True):
        cmd=list(map(str,cmd));result=subprocess.run(cmd,cwd=out,env=run_env,capture_output=True,timeout=180)
        log=out/(name+'.log');log.write_bytes(result.stdout+result.stderr);artifacts[str(log)]=sha(log)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=result.returncode,log=str(log)))
        if success:assert result.returncode==0,(name,result.returncode,log)
        else:assert result.returncode!=0,(name,'mutant unexpectedly passed')
        return (result.stdout+result.stderr).decode('utf-8',errors='replace')

    batch=a.vs/'VC/Auxiliary/Build/vcvarsall.bat';inputs[str(batch.resolve())]=sha(batch)
    script=out/'msvc-env.cmd';script.write_text('@echo off\ncall "'+str(batch)+'" amd64 >nul\nif errorlevel 1 exit /b %errorlevel%\nset\n',encoding='utf-8')
    generated[str(script)]=sha(script)
    result=subprocess.run([str(Path(os.environ['SystemRoot'])/'System32/cmd.exe'),'/d','/c',str(script)],capture_output=True,timeout=60)
    assert result.returncode==0
    values=dict(line.split('=',1) for line in result.stdout.decode(errors='replace').splitlines() if '=' in line and not line.startswith('='))
    msvc_env=dict(env)
    for key in ('PATH','INCLUDE','LIB','LIBPATH','VCToolsInstallDir'):
        msvc_env[key]=next(v for k,v in values.items() if k.upper()==key.upper())
    msvc_env['VSLANG']='1033'
    gcc=Path(native['sdkRoot'])/'bin/g++.exe';msvc=Path(msvc_env['VCToolsInstallDir'])/'bin/Hostx64/x64/cl.exe'
    for f in (gcc,msvc):inputs[str(f)]=sha(f)
    includes=[project/'core/src',project/'engine/cpu/include']
    objects={};executables={}
    for label,compiler,run_env in (('gcc',gcc,env),('msvc',msvc,msvc_env)):
        folder=out/label;folder.mkdir();objects[label]=[]
        for source in sources:
            obj=folder/(source.stem+'.obj');dep=folder/(source.stem+'.deps')
            if label=='gcc':
                cmd=[compiler,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-cast-function-type','-Wno-misleading-indentation',
                     '-Wno-volatile','-Wno-unused-but-set-variable',
                     *['-I'+str(f) for f in includes],'-MD','-MT','lqemu','-MF',dep,'-c',source,'-o',obj]
            else:
                cmd=[compiler,'/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS',*['/I'+str(f) for f in includes],
                     '/sourceDependencies',dep,'/c',source,'/Fo'+str(obj)]
            run('compile-'+label+'-'+source.stem,cmd,run_env)
            if label=='gcc':deps=dependencies(dep.read_bytes(),out)
            else:deps=[Path(f) for f in json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes']]+[source]
            for f in deps:closures[str(f.resolve())]=sha(f)
            generated[str(dep)]=sha(dep);artifacts[str(obj)]=sha(obj);objects[label].append(obj)
        exe=folder/'scheduler-checkpoint.exe'
        flags=['-municode','-static-libgcc','-static-libstdc++',*objects[label],'-o',exe] if label=='gcc' else ['/nologo',*objects[label],'/Fe'+str(exe)]
        run('link-'+label,[compiler,*flags],run_env);artifacts[str(exe)]=sha(exe);executables[label]=exe
    observations=[]
    modes=('baseline','return','explicit','throw','retry','reenter','stop','reset','worker')
    for hz in (12000000,16000000,168000000):
        states=[];rams=[]
        for label,exe in executables.items():
            for mode in modes:
                ram=out/(label+'-'+str(hz)+'-'+mode+'.ram')
                body=run('fence-'+label+'-'+str(hz)+'-'+mode,[exe,dll,descriptor,hz,mode,ram])
                assert 'Scheduler checkpoint fence passed:' in body and 'quarantined' not in body
                assert 'RCU callbacks drained and thread joined; pending=0' in body
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('schedulerCheckpointState=')))
                states.append(state);rams.append(ram.read_bytes());artifacts[str(ram)]=sha(ram)
                observations.append(dict(compiler=label,hz=hz,mode=mode,state=state,ramSha256=sha(ram)))
        assert all(s==states[0] for s in states) and all(r==rams[0] for r in rams) and len(rams[0])==128*1024
    regressions=[]
    for row in prior['commands']:
        if not row['name'].startswith('core-'):continue
        cmd=list(row['command']);cmd[-1]=str(out/('regression-'+row['name']+'.ram'))
        body=run('regression-'+row['name'],cmd);assert 'Core checkpoint owner/thread/reentry/generation guards passed' in body
        regressions.append(row['name'])
    assert len(regressions)==18
    owner_test=project/'core/test/core/simulation/SchedulerOwnerRetentionTest.cpp';inputs[str(owner_test)]=sha(owner_test)
    for label,compiler,run_env in (('gcc',gcc,env),('msvc',msvc,msvc_env)):
        exe=out/(label+'-owner-retention.exe');obj=out/(label+'-owner-retention.obj')
        if label=='gcc':cmd=[compiler,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-static-libgcc','-static-libstdc++',
            *['-I'+str(f) for f in includes],owner_test,objects[label][2],'-o',exe]
        else:cmd=[compiler,'/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD',*['/I'+str(f) for f in includes],
            owner_test,objects[label][2],'/Fo'+str(obj),'/Fe'+str(exe)]
        run('compile-owner-retention-'+label,cmd,run_env);artifacts[str(exe)]=sha(exe)
        body=run('owner-retention-'+label,[exe]);assert 'Scheduler resident owner: identity=stable' in body
    mutations=[];scheduler=sources[2].read_text(encoding='utf-8')
    for name,old,new,mode in (
        ('omit-return-rollback','    m_settledCallbackOwner = previousOwner;\n    rollbackSpeculationLocked(lock);\n    mergePendingDirtyLocked();',
         '    m_settledCallbackOwner = previousOwner;\n    mergePendingDirtyLocked();','return'),
        ('omit-exception-rollback','        m_settledCallbackOwner = previousOwner;\n        rollbackSpeculationLocked(lock);\n        throw;',
         '        m_settledCallbackOwner = previousOwner;\n        throw;','throw')):
        assert scheduler.count(old)==1
        folder=out/name;folder.mkdir();source=folder/'Scheduler.cpp';source.write_text(scheduler.replace(old,new),encoding='utf-8',newline='\n')
        generated[str(source)]=sha(source);obj=folder/'Scheduler.obj';exe=folder/'mutant.exe'
        run('compile-'+name,[gcc,'-std=c++20','-O2','-Wno-volatile',*['-I'+str(f) for f in includes+[sources[2].parent]],'-c',source,'-o',obj])
        run('link-'+name,[gcc,'-municode','-static-libgcc','-static-libstdc++',objects['gcc'][0],objects['gcc'][1],obj,objects['gcc'][3],'-o',exe])
        artifacts[str(obj)]=sha(obj);artifacts[str(exe)]=sha(exe)
        body=run('mutation-'+name,[exe,dll,descriptor,16000000,mode,folder/'unused.ram'],success=False)
        assert 'Scheduler checkpoint' in body
        mutations.append(dict(name=name,mode=mode,detected=True))
    for group in (inputs,generated,artifacts,closures):
        for f,h in group.items():assert sha(f)==h,f
    for group in ('generated','artifacts','closures'):
        for f,h in prior[group].items():assert sha(f)==h,f
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        observations=observations,regressions=regressions,mutations=mutations,functionalProcesses=76,fenceProcesses=54,regressionProcesses=18,
        ownerRetentionProcesses=2,mutationProcesses=2,
        fullRamEqual=True,compilerJobs=1,nativeRebuild=False,providerPromoted=False,
        automaticProductSpeculation=False,continuousBatchReservationImplemented=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=76,compilers=['gcc','msvc'])))


if __name__=='__main__':main()
