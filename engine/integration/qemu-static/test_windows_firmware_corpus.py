"""Replay accepted real-firmware circuits against the portable Windows Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import traceback
import uuid
import zipfile
from test_service_api import ROOT,sha,save,vc_environment


def trace(body):
    prefixes=('hal','ioRam=','ioEdges=','ioWrites=','dma','UART TRACE ','UART STATE ','ARDUINO TRACE ',
        'ARDUINO STATE ','UART MONITOR ','XTENSA DUAL CIRCUIT ','XTENSA DUAL CORE ','AVR clock C/Core:',
        'Checked F411 HAL:','Checked STM32 HAL:')
    return [line.strip() for line in body.splitlines() if line.startswith(prefixes)]


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--compiler',choices=['gcc','msvc'],required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--smoke',action='store_true');p.add_argument('--build-base',type=Path)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    commands=[];runs=[];protected={};artifacts={};cases=[];source_delta={}

    def load(path):
        path=Path(path);protected[str(path.resolve())]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    indices={}
    def bind(report,path):
        if id(report) not in indices:
            index={}
            for group in ('inputs','artifacts','protected','external'):
                for name,digest in report.get(group,{}).items():index.setdefault(Path(name).resolve(),digest)
            if report.get('provider'):index.setdefault(Path(report['provider']).resolve(),report['providerSha256'])
            indices[id(report)]=index
        path=str(path);digest=indices[id(report)].get(Path(path).resolve())
        assert digest and sha(path)==digest,('unbound corpus input',path)
        protected[path]=digest
    def add_case(kind,record,report,reference,epochs,cores=1):
        cmd=record['command'];name=kind+'-'+record['name']
        for path in cmd[1:4]:bind(report,path)
        target=Path(cmd[0]).stem;log=out/'reference'/(name+'.log');log.parent.mkdir(exist_ok=True);log.write_bytes(reference)
        cases.append(dict(name=name,kind=kind,command=cmd,target=target,environment=record.get('environment',{}),
            clock=record.get('clock','rational'),epochs=epochs,cores=cores,reference=str(log),referenceSha256=sha(log)))

    port_manifest=load(ROOT/'docs/auditoria/execucao/r02-core-windows-portability/manifesto.json')
    selected=next(r for r in port_manifest['reports'] if r.get('compiler')==a.compiler)
    assert sha(selected['path'])==selected['sha256'];base=load(selected['path'])
    for group in ('artifacts','protected'):
        for path,digest in base[group].items():assert sha(path)==digest,path;protected[path]=digest
    for path,digest in base['inputs'].items():
        if sha(path)==digest:protected[path]=digest;continue
        assert Path(path)==ROOT/'core/CMakeLists.txt',path
        old=Path(selected['path']).parent/'source/core/CMakeLists.txt';assert sha(old)==digest
        snapshot=out/'baseline-CMakeLists.txt';snapshot.write_bytes(old.read_bytes());protected[str(snapshot)]=digest
        source_delta[path]=dict(before=digest,after=sha(path),snapshot=str(snapshot))

    hal_dir=ROOT/'docs/auditoria/execucao/r04-clock-compare';manifest=load(hal_dir/'manifesto.json')
    archive=hal_dir/manifest['archive'];assert sha(archive)==manifest['archiveSha256'];protected[str(archive)]=sha(archive)
    with zipfile.ZipFile(archive) as z:
        hal=json.loads(z.read('reports/hal.json'));assert hal['passed'] and len(hal['cases'])==67
        for case in hal['cases']:
            body=z.read('logs/hal/'+case['log'])
            # The published archive binds the textual reference; the DLL/ELF
            # and descriptor below still bind to their original binary hashes.
            add_case('hal',case,hal,body,1)
    avr=load(ROOT/'docs/auditoria/execucao/r07-avr-relogio-c-core/manifesto.json');assert avr['passed']
    avr_commands={c['name']:c for c in avr['commands']}
    for name in avr['clockCases']:
        case=avr_commands[name];log=Path(case['command'][3]).parent/(name+'.log');assert log.is_file(),log
        add_case('avr',case,avr,log.read_bytes(),2)
    sam_manifest=load(ROOT/'docs/auditoria/execucao/r09-sam-monitor-storage/manifesto.json')
    assert sha(sam_manifest['reports']['campaign']['path'])==sam_manifest['reports']['campaign']['sha256']
    sam_path=Path(sam_manifest['reports']['campaign']['path']);sam=load(sam_path);assert sam['passed'] and not sam['smoke']
    sam_commands={c['name']:c for c in sam['commands']}
    for row in sam['runs']:
        if row['kind']!='native':continue
        case=sam_commands[row['name']];log=sam_path.parent/case['log'];assert sha(log)==case['logSha256']
        add_case('sam',case,sam,log.read_bytes(),row['epochs'])
    xm=load(ROOT/'docs/auditoria/execucao/r06-xtensa-dois-cores/manifesto.json')
    xp=Path(xm['campaigns']['core']);xtensa=load(xp);assert xtensa['passed']
    xc={c['name']:c for c in xtensa['commands']}
    for row in xtensa['runs']:
        if row.get('kind')!='dual':continue
        case=xc[row['name']];log=xp.parent/case['log'];assert sha(log)==case['logSha256']
        add_case('xtensa',case,xtensa,log.read_bytes(),row['epochs'],2)
    assert len(cases)==131,len(cases)
    for case in cases:protected[case['reference']]=case['referenceSha256']
    save(out/'corpus.json',cases)

    names=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/cmake','core/CMakeLists.txt',
        'engine/core','engine/cpu/include','engine/cpu/avr','engine/ip','engine/periph','engine/signal','engine/chips','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    names+=['engine/integration/qemu-static/test_windows_firmware_corpus.py','engine/integration/qemu-static/test_service_api.py']
    inputs={str(ROOT/n):sha(ROOT/n) for n in set(names)}
    for name in set(names):
        f=ROOT/name;copy=out/'source'/name;copy.parent.mkdir(parents=True,exist_ok=True);copy.write_bytes(f.read_bytes())
    env=dict(os.environ) if a.compiler=='gcc' else vc_environment()
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    if a.compiler=='gcc':cc='C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe';cxx='C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe'
    else:cc=cxx=shutil.which('cl',path=env['PATH'])
    for tool in (cc,cxx):inputs[tool]=sha(tool)
    def run(name,cmd,current=None,timeout=600):
        cmd=list(map(str,cmd));start=time.monotonic()
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=current or env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        log=out/(name+'.log');commands.append(dict(name=name,command=cmd,returncode=r.returncode,seconds=time.monotonic()-start,
            environment={k:v for k,v in (current or env).items() if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_'))},log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,log.read_text(errors='replace')[-9000:])
        return log.read_text(encoding='utf-8',errors='replace')
    original=Path(base['build'])
    if a.build_base:
        phase=load(a.build_base/'build-state.json');assert phase['compiler']==a.compiler
        for path,digest in phase['inputs'].items():assert sha(path)==digest,path
        original=Path(phase['build'])
    for f in original.rglob('*.obj'):protected[str(f)]=sha(f)
    build=out/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
    targets=sorted({case['target'] for case in cases})
    run('configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,
        '-DCMAKE_CXX_COMPILER='+cxx,'-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)])
    try:run('build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],timeout=1800)
    finally:save(out/'build-state.json',dict(compiler=a.compiler,build=str(build),inputs=inputs,protected=protected,
        objects={str(f):sha(f) for f in build.rglob('*.obj')}))
    for target in targets:artifacts[str(build/(target+'.exe'))]=sha(build/(target+'.exe'))
    for case in cases:
        if a.smoke and case['name'] not in ('hal-f411-hal-1-0','avr-atmega328p-clock-c-1-0','avr-atmega32u4-clock-c-1-0',
            'sam-replay-replay-uart-0-0-exclusive-idle1','sam-replay-replay-regression-arduino-native-0-0-exclusive-idle1',
            'xtensa-dual-esp32-1-0','xtensa-dual-esp32s3-1-0'):continue
        cmd=list(case['command']);cmd[0]=str(build/(case['target']+'.exe'));current=dict(env);current.update(case['environment'])
        current['LASECSIMUL_LQEMU_CLOCK']=case['clock']
        body=run(case['name'],cmd,current,timeout=120)
        assert 'PULADO' not in body,case['name']
        expected=trace(Path(case['reference']).read_text(encoding='utf-8',errors='replace'));observed=trace(body)
        assert expected==observed,(case['name'],expected[:3],observed[:3])
        runs.append(dict(name=case['name'],kind=case['kind'],epochs=case['epochs'],cores=case['cores'],traceEqual=True,passed=True))
        save(out/'runs.json',runs)
    assert len(runs)==(7 if a.smoke else 131),len(runs)
    for group in (inputs,protected,artifacts):
        for path,digest in group.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,compiler=a.compiler,smoke=a.smoke,inputs=inputs,protected=protected,artifacts=artifacts,
        commands=commands,runs=runs,build=str(build),sourceDelta=source_delta,compilerJobs=2,testsSequential=True,
        nativeProvidersRebuilt=False,physicalBoardAcceptance=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,compiler=a.compiler,processes=len(runs),output=str(out))))


if __name__=='__main__':
    try:main()
    except Exception as error:
        if '--output' in sys.argv:
            directory=Path(sys.argv[sys.argv.index('--output')+1])
            if directory.is_dir():
                save(directory/'failure.json',dict(type=type(error).__name__,error=str(error),traceback=traceback.format_exc()))
                (directory/'runner-failed.py').write_bytes(Path(__file__).read_bytes())
        raise
