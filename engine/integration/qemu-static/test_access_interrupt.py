"""Exercise accepted-state access preemption and checkpoint recovery.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
from native_packet_sdk import environment, sha, save
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT, vc_environment


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('native','output','before','descriptor'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    native=json.loads(args.native.read_text(encoding='utf-8')); verify(native)
    provider=Path(native['provider']); assert provider.is_file()
    out=args.output.resolve(); out.mkdir(parents=True,exist_ok=False)
    descriptor=args.descriptor.resolve(); assert descriptor.is_file()
    sources={
        'scheduler':ROOT/'core/src/simulation/Scheduler.cpp',
        'session':ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',
        'service':ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp',
        'accessinterrupt':ROOT/'core/test/core/simulation/SchedulerAccessInterruptTest.cpp',
        'access':ROOT/'core/test/core/simulation/SchedulerSpeculationAccessTest.cpp',
        'interrupt':ROOT/'core/test/core/simulation/SchedulerSpeculationInterruptTest.cpp',
        'poll':ROOT/'core/test/core/simulation/SchedulerSpeculationPollTest.cpp',
        'frontier':ROOT/'core/test/core/simulation/SchedulerSpeculationFrontierTest.cpp',
        'retention':ROOT/'core/test/core/simulation/SchedulerOwnerRetentionTest.cpp',
        'nativeaccess':ROOT/'engine/tests/core_checked_access_reservation.cpp',
    }
    inputs={str(f.resolve()):sha(f) for f in [args.native,args.before,provider,descriptor,Path(__file__),*sources.values()]}
    artifacts={}; closures={}; commands=[]; cases=[]
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    msvc=vc_environment(); msvc['VSLANG']='1033'
    for key in list(msvc):
        if key.startswith(('LQEMU_','LASECSIMUL_')):msvc.pop(key)
    msvc['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,run_env,code=0):
        cmd=list(map(str,cmd)); log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(cmd,cwd=out,env=run_env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        assert result.returncode==code,(name,result.returncode,log)
        return log.read_text(encoding='utf-8',errors='replace')
    for label,compiler,run_env in (
        ('gcc',Path(native['sdkRoot'])/'bin/g++.exe',env),
        ('msvc',Path(shutil.which('cl.exe',path=msvc['PATH'])),msvc)):
        inputs[str(compiler)]=sha(compiler)
        folder=out/label; folder.mkdir(); objects={}; exes={}
        for kind,source in {**sources,'before':args.before}.items():
            obj=folder/(kind+'.obj'); dep=folder/(kind+'.deps')
            includes=[ROOT/'core/src',ROOT/'core/src/simulation',ROOT/'engine/cpu/include']
            if label=='gcc':
                flags=['-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-cast-function-type',
                    '-Wno-misleading-indentation','-Wno-volatile','-Wno-unused-but-set-variable',
                    *['-I'+str(p) for p in includes],'-MD','-MT','lqemu','-MF',dep,'-x','c++','-c',source,'-o',obj]
            else:
                flags=['/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS',
                    *['/I'+str(p) for p in includes],'/sourceDependencies',dep,'/TP','/c',source,'/Fo'+str(obj)]
            run('compile-'+label+'-'+kind,[compiler,*flags],run_env)
            files=dependencies(dep.read_bytes(),out) if label=='gcc' else [source,*map(Path,json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes'])]
            for f in files:closures[str(f.resolve())]=sha(f)
            artifacts[str(obj)]=sha(obj); artifacts[str(dep)]=sha(dep); objects[kind]=obj
        for kind in (*sources.keys(),'before'):
            if kind in ('scheduler','session','service'):continue
            native_case=kind=='nativeaccess'
            linked=[objects['before' if kind=='before' else 'scheduler'],objects['accessinterrupt' if kind=='before' else kind]]
            if native_case:linked.extend([objects['session'],objects['service']])
            exe=folder/(kind+'.exe')
            flags=[*(['-municode'] if native_case else []),'-static-libgcc','-static-libstdc++',*linked,'-o',exe] if label=='gcc' else ['/nologo',*linked,'/Fe'+str(exe)]
            run('link-'+label+'-'+kind,[compiler,*flags],run_env); artifacts[str(exe)]=sha(exe); exes[kind]=exe
        for repeat in range(10):
            body=run('access-interrupt-'+label+'-'+str(repeat),[exes['accessinterrupt']],run_env)
            assert 'Scheduler access interrupt passed: scenarios=7 speculativeReads=0' in body
            cases.append(dict(kind='access-interrupt',compiler=label,repeat=repeat,scenarios=7))
        for kind in ('access','interrupt','poll','frontier','retention'):
            run('regression-'+label+'-'+kind,[exes[kind]],run_env)
            cases.append(dict(kind=kind,compiler=label))
        body=run('negative-before-'+label,[exes['before']],run_env,code=1)
        assert 'access interrupt line' in body and 'std::chrono::steady_clock::now()<end' in body
        for hz in (12000000,16000000,168000000):
            for mode in ('reader','writer','try','failure','interrupt'):
                body=run('native-'+label+'-'+str(hz)+'-'+mode,[exes['nativeaccess'],provider,descriptor,hz,mode],run_env)
                assert 'RAM=128KiB registers=16 exactClock=1 MMIO=0' in body
                row=dict(kind='native-access',compiler=label,hz=hz,mode=mode)
                if mode=='interrupt':
                    match=re.search(r'accessNativePreemption cycles=(\d+) budget=(\d+) interrupts=1',body); assert match
                    row.update(cycles=int(match[1]),budget=int(match[2])); assert 0<row['cycles']<row['budget']
                cases.append(row)
    for group in (inputs,closures,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    for file in set(inputs)|set(closures):
        p=Path(file)
        if p.is_relative_to(ROOT):
            target=out/'source'/p.relative_to(ROOT);target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(p,target)
    save(out/'report.json',dict(passed=True,inputs=inputs,closures=closures,artifacts=artifacts,
        commands=commands,cases=cases,functionalProcesses=len(cases),negativeControls=2,
        accessInterruptScenarios=140,nativeAccessProcesses=30,nativePreemptions=6,
        compilersSequential=True,throughputMeasured=False,futureTimeAccepted=False))
    print(json.dumps(dict(passed=True,output=str(out),functionalProcesses=len(cases),negativeControls=2)))

if __name__=='__main__':main()
