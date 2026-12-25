# SPDX-License-Identifier: GPL-3.0-or-later
"""Run 1,000 slot rebindings with a persistent peer through the real Core host."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    native=json.loads(args.native.read_text());assert native['passed'] and not native['diagnosticHooks'];verify(native)
    provider=Path(native['provider']);inputs={str(args.native.resolve()):sha(args.native),str(args.descriptor.resolve()):sha(args.descriptor)}
    sources=[ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/test/core/mcu/CheckedCpuServiceTest.cpp']
    snapshots=out/'source';snapshots.mkdir()
    for file in sources+[Path(__file__).resolve(),Path(__file__).with_name('test_service_api.py'),Path(__file__).with_name('prepare_provider_resources.py'),Path(__file__).with_name('test_context_retirement.py')]:
        inputs[str(file)]=sha(file);shutil.copy2(file,snapshots/file.name)
    commands,artifacts,rows=[],{},[]
    environments={'msvc':vc_environment(),'gcc':dict(os.environ)}
    for env in environments.values():
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        for key in list(env):
            if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
        env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,command,compiler,expected=0,timeout=300):
        command=list(map(str,command));log=out/(name+'.log');started=time.perf_counter()
        with log.open('wb') as stream:
            result=subprocess.run(command,cwd=ROOT,env=environments[compiler],stdout=stream,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=command,returncode=result.returncode,expected=expected,log=log.name,logSha256=sha(log),wallSeconds=time.perf_counter()-started))
        save(out/'commands.json',commands);text=log.read_text(encoding='utf-8',errors='replace')
        assert result.returncode==expected,(name,text[-3000:]);return text
    executables={}
    includes=[ROOT/'core/src',ROOT/'core/include',ROOT/'engine/cpu/include']
    for compiler in ('gcc','msvc'):
        directory=out/compiler;directory.mkdir();objects=[]
        tool=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe') if compiler=='gcc' else Path(shutil.which('cl',path=environments[compiler]['PATH']))
        inputs[str(tool)]=sha(tool)
        for source in sources:
            obj=directory/(source.stem+'.obj')
            if compiler=='gcc':
                dep=directory/(source.stem+'.d')
                command=[tool,'-std=c++20','-O2','-MD','-MF',dep,'-MT','service-deps',*['-I'+str(path) for path in includes],'-c',source,'-o',obj]
            else:command=[tool,'/nologo','/std:c++20','/EHsc','/O2','/showIncludes',*['/I'+str(path) for path in includes],'/c',source,'/Fo'+str(obj)]
            text=run(compiler+'-compile-'+source.stem,command,compiler)
            closure=dependencies(dep.read_bytes(),ROOT) if compiler=='gcc' else [Path(match[1].strip()).resolve() for line in text.splitlines() if (match:=re.match(r'Note: including file:\s+(.*)',line))]
            assert len(closure)>30
            for file in closure:inputs[str(file)]=sha(file)
            artifacts[str(obj)]=sha(obj);objects.append(obj)
        exe=directory/'service.exe'
        command=[tool,'-static','-municode',*objects,'-o',exe] if compiler=='gcc' else [tool,'/nologo','/Fe'+str(exe),*objects]
        run(compiler+'-link',command,compiler);artifacts[str(exe)]=sha(exe);executables[compiler]=exe
    for compiler,exe in executables.items():
        text=run(compiler+'-legacy-default',[exe,provider,args.descriptor,'normal'],compiler)
        assert 'CORE_SERVICE sessions=65 ' in text and 'generationChecked=64 ' in text and 'SERVICE_RESOURCE_SAMPLE=' not in text
        for value in ('63','4097','1000x'):
            assert 'parsed>=64 && parsed<=4096' in run(compiler+'-invalid-'+value,[exe,provider,args.descriptor,'normal',value],compiler,expected=1)
        text=run(compiler+'-broken',[exe,provider,args.descriptor,'broken','1000'],compiler,expected=1)
        assert 'result==8+round%97' in text
        for mode in ('normal','frontier','throw'):
            name=compiler+'-'+mode+'-1000';text=run(name,[exe,provider,args.descriptor,mode,'1000'],compiler)
            assert 'CORE_SERVICE sessions=1001 cores=2 reusable=1 mappingsReleased=1 busyClosePreserved=1 ownerRefused=1 ' in text
            assert 'terminalClosed=1' in text and 'generationChecked=1000 ' in text
            assert ('callbackExceptions=1' if mode=='throw' else 'callbackExceptions=0') in text
            samples=[json.loads(line.split('=',1)[1]) for line in text.splitlines() if line.startswith('SERVICE_RESOURCE_SAMPLE=')]
            assert [sample['round'] for sample in samples]==list(range(64,1000,64))+[1000]
            first,last=samples[0],samples[-1]
            rows.append(dict(compiler=compiler,mode=mode,passed=True,sessions=1001,rebindings=1000,resourceSamples=len(samples),
                firstRound=first['round'],lastRound=last['round'],firstPrivateBytes=first['privateBytes'],lastPrivateBytes=last['privateBytes'],
                privateDeltaBytes=last['privateBytes']-first['privateBytes'],peakPrivateBytes=max(s['privateBytes'] for s in samples),
                firstWorkingSetBytes=first['workingSetBytes'],lastWorkingSetBytes=last['workingSetBytes'],peakWorkingSetBytes=max(s['workingSetBytes'] for s in samples),
                firstHandles=first['handles'],lastHandles=last['handles'],peakHandles=max(s['handles'] for s in samples),
                cpuSeconds=(last['cpuNs']-first['cpuNs'])/1e9,wallSampleSeconds=(last['elapsedNs']-first['elapsedNs'])/1e9))
            save(out/'runs.json',rows);print(json.dumps(rows[-1]),flush=True)
    verify(native)
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,rows=rows,
        provider=str(provider),providerSha256=native['providerSha256'],logicalSessions=sum(row['sessions'] for row in rows),
        rebindings=sum(row['rebindings'] for row in rows),defaultCompatibilitySessions=130,brokenProgramsRejected=2,invalidRoundControls=6,
        nativeRebuilt=False,compilerJobs=1,testsSequential=True,nativeRestartTested=False,unloadTested=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,rebindings=6000,logicalSessions=6006)))


if __name__=='__main__':main()
