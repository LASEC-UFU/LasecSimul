"""Build the complete Windows Core with one compiler and verify crash containment.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--compiler',choices=['gcc','msvc'],required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--build-base',type=Path)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    selected=subprocess.check_output(['git','ls-files','core','engine/cpu','engine/core','engine/ip','engine/periph','engine/chips',
        'engine/signal','project/schema','project/proto'],cwd=ROOT,text=True).splitlines()
    selected=[n for n in selected if Path(n).suffix in {'.c','.cpp','.h','.hpp','.cmake','.txt','.json','.xml','.py','.xsd'}]
    selected+=['core/test/core/plugins/CrashGuardWindowsTest.cpp','engine/integration/qemu-static/test_windows_core_portability.py',
        'engine/integration/qemu-static/test_service_api.py','core/src/platform/WindowsThreadHandle.hpp']
    inputs={str(ROOT/n):sha(ROOT/n) for n in set(selected)};commands=[];runs=[];protected={};delta={}
    for n in set(selected):
        target=out/'source'/n;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes((ROOT/n).read_bytes())
    env=dict(os.environ) if a.compiler=='gcc' else vc_environment()
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    if a.compiler=='gcc':cc='C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe';cxx='C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe'
    else:cc=cxx=shutil.which('cl',path=env['PATH'])
    for tool in (cc,cxx):inputs[tool]=sha(tool)
    if a.compiler=='gcc':
        for n in ('include/excpt.h','include/pthread.h','bin/libwinpthread-1.dll'):
            path=Path('C:/SourceCode/tools/msys64/ucrt64')/n;inputs[str(path)]=sha(path)
    build=out/'build'
    if a.build_base:
        previous=json.loads((a.build_base/'build-state.json').read_text(encoding='utf-8'));assert previous['compiler']==a.compiler
        for name,digest in previous['objects'].items():assert sha(name)==digest,name;protected[name]=digest
        for name,digest in previous['inputs'].items():
            if sha(name)==digest:continue
            path=Path(name);assert path.is_relative_to(ROOT),name
            saved=a.build_base/'source'/path.relative_to(ROOT);assert sha(saved)==digest,name
            protected[str(saved)]=digest;delta[name]=dict(before=digest,after=sha(name),snapshot=str(saved))
        shutil.copytree(previous['build'],build,copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
        (build/'CMakeCache.txt').write_bytes(b'')

    def run(name,cmd,expected=0,timeout=1800):
        start=time.monotonic();cmd=list(map(str,cmd))
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,
            seconds=time.monotonic()-start,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert (r.returncode & 0xffffffff)==expected,(name,r.returncode,log.read_text(errors='replace')[-9000:])
        return log.read_text(encoding='utf-8',errors='replace')

    targets=['crash_guard_windows_test','mcu_crash_resilience_test','python_runtime_test','checked_monitor_storage_test','monitor_byte_queue_test','qemu_process_manager_test']
    run('configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,
        '-DCMAKE_CXX_COMPILER='+cxx,'-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)])
    try:run('build',['cmake','--build',build,'--target','lasecsimul-core','checked_mcu_campaign','--parallel','2'])
    finally:
        save(out/'build-state.json',dict(compiler=a.compiler,build=str(build),inputs=inputs,protected=protected,sourceDelta=delta,
            objects={str(f):sha(f) for f in build.rglob('*.obj')}))
    for target in targets:
        body=run(target,[build/(target+'.exe')],timeout=60)
        assert 'PULADO' not in body,target
        if target=='crash_guard_windows_test':assert 'actualAV=contained' in body
        elif target=='python_runtime_test':assert 'Python runtime STEP_BATCH/watchdog/restart: OK' in body
        runs.append(dict(name=target,passed=True))
    run('outside-guard',[build/'crash_guard_windows_test.exe','--outside'],0xc0000005,timeout=30)
    # CTest must classify the new test, not silently exclude it from the suite.
    ctest=run('ctest-inventory',['ctest','--test-dir',build,'--show-only=json-v1'])
    inventory=json.loads(ctest);names={t['name']:t for t in inventory['tests']}
    assert all(n in names for n in ('crash_guard_windows','mcu_crash_resilience','python_runtime','qemu_process_manager'))
    labels=next(p['value'] for p in names['crash_guard_windows']['properties'] if p['name']=='LABELS');assert 'hermetic' in labels,labels
    artifacts={str(build/(n+'.exe')):sha(build/(n+'.exe')) for n in targets+['lasecsimul-core']}
    for group in (inputs,protected,artifacts):
        for name,digest in group.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,compiler=a.compiler,inputs=inputs,protected=protected,artifacts=artifacts,sourceDelta=delta,
        build=str(build),commands=commands,runs=runs,compilerJobs=2,testsSequential=True,nativeProviderRebuilt=False,
        cleanMachineReproduction=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,compiler=a.compiler,output=str(out))))


if __name__=='__main__':main()
