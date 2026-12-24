"""Original Arduino digital API through the real Core, GPIO and Scheduler.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import uuid
import zipfile
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('engine','circuit','library','framework','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--constructor',action='store_true');p.add_argument('--reuse-reviewed-core',action='store_true')
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={};protected={};artifacts={};commands=[];builds={};runs=[];deltas={}
    def load(path):
        path=Path(path).resolve();protected[str(path)]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    engine=load(a.engine);assert engine['passed'] and engine['checkedExperiment']
    sdk={key:load(getattr(a,key)) for key in ('circuit','library','framework')}
    for key,r in sdk.items():
        assert r['compiled'] and not r['sdkPatched'] and r['libraryEntry']==(key!='framework')
        assert r['circuit']==(key=='circuit')
        for group in ('inputs','upstream','artifacts'):
            for file,digest in r[group].items():assert sha(file)==digest,file;protected[file]=digest
    providers={}
    for compiler in ('gcc','msvc'):
        path=Path(engine['builds'][compiler]['path'])/'engine/lqemu-cpu-avr.dll'
        assert sha(path)==engine['artifacts'][str(path)];providers[compiler]=path;protected[str(path)]=sha(path)
    manifest_path=ROOT/'docs/auditoria/execucao/r02-windows-firmware-corpus/manifesto.json';manifest=load(manifest_path)
    archive=manifest_path.parent/manifest['archive'];assert sha(archive)==manifest['archiveSha256'];protected[str(archive)]=sha(archive)
    with zipfile.ZipFile(archive) as z:
        previous_cmake=z.read('source/core/CMakeLists.txt').decode('utf-8').replace('\r\n','\n')
        previous_header=z.read('source/engine/cpu/avr/prototype.h').decode('utf-8')
        previous_sources={name:z.read('source/'+name) for name in ('core/CMakeLists.txt','engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h','core/test/core/mcu/CheckedAvrExecutionTest.cpp')}
    cmake=ROOT/'core/CMakeLists.txt';current=cmake.read_text(encoding='utf-8')
    addition='    add_executable(checked_avr_arduino_digital_test test/core/mcu/CheckedAvrArduinoDigitalTest.cpp ${TEST_COMMON_SOURCES})\n    target_include_directories(checked_avr_arduino_digital_test PRIVATE include src)\n    target_link_libraries(checked_avr_arduino_digital_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)\n'
    assert current.count(addition)==1 and current.replace(addition,'')==previous_cmake
    def tokens(text):return re.sub(r'\s+','',re.sub(r'/\*.*?\*/|//[^\n]*','',text,flags=re.S))
    assert tokens(previous_header)==tokens((ROOT/'engine/cpu/avr/prototype.h').read_text())
    allowed={str(ROOT/name) for name in ('core/CMakeLists.txt','engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h','core/test/core/mcu/CheckedAvrExecutionTest.cpp')}
    for name in ('engine/integration/qemu-static/test_avr_arduino_core.py','engine/integration/qemu-static/test_service_api.py','engine/tests/avr_arduino_probe.c','core/test/core/mcu/CheckedAvrArduinoDigitalTest.cpp'):
        file=ROOT/name;inputs[str(file)]=sha(file)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,current_env=None,expected=0,timeout=180):
        cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=(current_env or env)['PATH']) or cmd[0];log=out/(name+'.log')
        with log.open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=current_env or env,stdout=f,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-5000:])
        return log.read_text(encoding='utf-8',errors='replace')
    references={}
    for compiler in ('gcc','msvc'):
        reference_path=Path(manifest['reports'][compiler]['path']);r=load(reference_path);references[compiler]=r
        assert r['passed'] and not r['smoke'] and sha(reference_path)==manifest['reports'][compiler]['sha256']
        delta=[]
        for file,digest in r['inputs'].items():
            actual=sha(file);inputs[file]=actual
            if actual!=digest:assert file in allowed,file;delta.append(dict(path=file,previous=digest,current=actual))
        deltas[compiler]=delta
        for group in ('protected','artifacts'):
            for file,digest in r[group].items():
                if sha(file)!=digest:
                    assert group=='protected' and file in allowed and r['inputs'][file]==digest,file
                    relative=Path(file).relative_to(ROOT);raw=previous_sources[relative.as_posix()]
                    assert hashlib.sha256(raw).hexdigest()==digest,file
                    snapshot=out/'baseline-source'/relative;snapshot.parent.mkdir(parents=True,exist_ok=True)
                    if snapshot.exists():assert snapshot.read_bytes()==raw
                    else:snapshot.write_bytes(raw)
                    protected[str(snapshot)]=digest
                else:protected[file]=digest
        directory=out/compiler;directory.mkdir();old=Path(r['build']);build=directory/'build'
        current_env=vc_environment() if compiler=='msvc' else dict(env);current_env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+current_env['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=current_env['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=current_env['PATH'])
        for tool in (cc,cxx):inputs[tool]=sha(tool)
        targets=['checked_avr_arduino_digital_test','checked_avr_clock_c_test']
        if a.reuse_reviewed_core:
            from link_avr_reviewed_core import link_reviewed
            build,before=link_reviewed(compiler,directory,ROOT/'core/test/core/mcu/CheckedAvrArduinoDigitalTest.cpp',cxx,current_env,run,inputs,protected,artifacts)
        else:
            shutil.copytree(old,build,copy_function=shutil.copy2)
            cache=build/'CMakeCache.txt';cache.rename(cache.with_name('CMakeCache.before-copy-'+uuid.uuid4().hex+'.txt'));cache.write_text('')
            before={str(f):sha(f) for f in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')};assert len(before)==80
            run(compiler+'-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,
                '-DCMAKE_CXX_COMPILER='+cxx,'-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
                '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
                '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)],current_env)
            try:run(compiler+'-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],current_env,timeout=1800)
            finally:save(directory/'build-state.json',dict(before=before,after={str(f):sha(f) for f in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}))
        for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
        builds[compiler]=dict(path=str(build),beforeObjects=before,unchangedObjects=sum(sha(f)==h for f,h in before.items()))
        probe=directory/'probe.exe';sources=[ROOT/'engine/tests/avr_arduino_probe.c',*[ROOT/('engine/cpu/avr/'+f+'.c') for f in ('prototype','gpio','timer0')]]
        cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),*sources,'/Fo'+str(directory)+'/', '/Fe'+str(probe)] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ROOT/'engine/cpu/avr'),*sources,'-o',probe]
        run(compiler+'-probe-build',cmd,current_env);artifacts[str(probe)]=sha(probe)
    for compiler in ('gcc','msvc'):
        build=Path(builds[compiler]['path']);probe=out/compiler/'probe.exe'
        for kind in ('library','framework'):
            for model,f in sdk[kind]['firmwares'].items():
                s=f['symbols'];name=compiler+'-'+kind+'-probe-'+model
                body=run(name,[probe,f['binary'],model,*[s['avr_digital_'+p] for p in ('input_pin','output_pin','results')]],expected=0 if kind=='library' else 1)
                assert 'opcode=0xffff' in body and 'results=1,0' in body if kind=='library' else 'opcode=0xffff' not in body
                runs.append(dict(name=name,kind=kind,passed=True))
        for model,f in sdk['circuit']['firmwares'].items():
            descriptor=Path(a.engine).resolve().parent/(model+'-16mhz-cpu.lqchip');protected[str(descriptor)]=sha(descriptor);s=f['symbols']
            for provider_name,provider in providers.items():
                for rate in ('1','1.5','2','2.5','3','0','switch'):
                    for origin in (0,1000000000003):
                        name=compiler+'-'+model+'-'+provider_name+'-'+rate+'-'+str(origin)
                        cmd=[build/'checked_avr_arduino_digital_test.exe',provider,descriptor,f['elf'],rate,origin,*[s['avr_digital_'+p] for p in ('input_pin','output_pin','results')]]
                        if a.constructor:cmd += [s['avr_ctor_cookie'],s['avr_ctor_calls']]
                        body=run(name,cmd);assert 'epochs=2 SDK=digitalAPI entry=own' in body;runs.append(dict(name=name,kind='circuit',epochs=2,passed=True))
                        if a.constructor:assert 'constructor=109 indirectCalls=2' in body
            for control in ('disconnected','wrong-output'):
                name=compiler+'-'+model+'-'+control
                cmd=[build/'checked_avr_arduino_digital_test.exe',providers[compiler],descriptor,f['elf'],'0',0,*[s['avr_digital_'+p] for p in ('input_pin','output_pin','results')]]
                if a.constructor:cmd += [s['avr_ctor_cookie'],s['avr_ctor_calls']]
                cmd += [control]
                body=run(name,cmd,expected=1);assert 'line ' in body;runs.append(dict(name=name,kind='control',passed=True))
        for case in references[compiler]['commands']:
            if not case['name'].startswith('avr-'):continue
            cmd=list(case['command']);cmd[0]=build/'checked_avr_clock_c_test.exe';cmd[1]=providers[compiler]
            name=compiler+'-regression-'+case['name'];body=run(name,cmd);assert 'epochs=2' in body;runs.append(dict(name=name,kind='regression',epochs=2,passed=True))
        save(out/'runs.json',runs)
    counts={kind:sum(row['kind']==kind for row in runs) for kind in ('library','framework','circuit','control','regression')}
    assert counts==dict(library=4,framework=4,circuit=112,control=8,regression=60),counts
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,counts=counts,
        builds=builds,sourceDelta=deltas,compilerJobs=2,testsSequential=True,sdkPatched=False,libraryEntry=True,constructor=a.constructor,
        coreRecompiled=not a.reuse_reviewed_core,clockClientRebuilt=not a.reuse_reviewed_core,frameworkStartupAccepted=False,fullAuditComplete=False))
    print('Arduino digital/Core passed: '+str(out))


if __name__=='__main__':main()
