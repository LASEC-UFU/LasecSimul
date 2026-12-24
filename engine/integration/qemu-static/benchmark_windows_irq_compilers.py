"""Interleave GCC/MSVC Core IRQ windows with one native provider and one ELF.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import time
import zipfile
from test_service_api import ROOT,sha,save,vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--pairs',type=int,default=14);p.add_argument('--duration-ms',type=int,default=100)
    a=p.parse_args();assert 2<=a.pairs<=30 and 100<=a.duration_ms<=1000
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={};protected={};commands=[];executables={}
    def load(path):
        path=Path(path);inputs[str(path.resolve())]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    manifest=load(ROOT/'docs/auditoria/execucao/r02-windows-firmware-corpus/manifesto.json')
    cores={c:load(manifest['reports'][c]['path']) for c in ('gcc','msvc')}
    for c,r in cores.items():
        assert r['passed'] and not r['smoke'] and sha(manifest['reports'][c]['path'])==manifest['reports'][c]['sha256']
        for group in ('inputs','protected','artifacts'):
            for name,digest in r[group].items():assert sha(name)==digest,name;protected[name]=digest
    clock_dir=ROOT/'docs/auditoria/execucao/r04-clock-compare';clock=load(clock_dir/'manifesto.json')
    archive=clock_dir/clock['archive'];assert sha(archive)==clock['archiveSha256'];inputs[str(archive)]=sha(archive)
    with zipfile.ZipFile(archive) as z:
        native=json.loads(z.read('reports/native.json'));pairs=json.loads(z.read('reports/pairs.json'))
    verify_native(native);library=Path(native['provider']);assert sha(library)==native['providerSha256']
    sample=next(c['command'] for c in pairs['commands'] if len(c['command'])==10 and c['command'][3].endswith('firmware-100000.elf'))
    descriptor=Path(sample[2]);elf=Path(sample[3]);broken=elf.with_name('firmware-100000-broken.elf')
    index={Path(f).resolve():d for f,d in pairs['protected'].items()}
    for path in (descriptor,elf,broken):assert sha(path)==index[path.resolve()];inputs[str(path.resolve())]=sha(path)
    source=ROOT/'engine/tests/core_checked_irq_bench.cpp';inputs[str(source)]=sha(source)
    inputs[str(Path(__file__).resolve())]=sha(__file__)
    (out/'core_checked_irq_bench.cpp').write_bytes(source.read_bytes());(out/'runner.py').write_bytes(Path(__file__).read_bytes())
    save(out/'native-reference.json',native)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    settings={k:v for k,v in env.items() if k.startswith('LASECSIMUL_LQEMU_')}
    def run(name,cmd,current=None,expected=0):
        cmd=list(map(str,cmd));start=time.monotonic()
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=current or env,stdout=log,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,
            seconds=time.monotonic()-start,environment=settings,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-6000:])
        return log.read_text(encoding='utf-8',errors='replace')
    includes=[ROOT/p for p in ('core/src','core/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    # Finish BOTH compiler/link phases before the first functional or timed window.
    for compiler in ('gcc','msvc'):
        build=Path(cores[compiler]['build']);objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'));assert len(objects)==80
        for path in objects:protected[str(path)]=sha(path)
        ninja=build/'build.ninja';inputs[str(ninja)]=sha(ninja)
        section=ninja.read_text(encoding='utf-8').split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
        found=re.findall(r'CMakeFiles[\\/]lasecsimul_test_common\.dir[\\/][^ ]+\.obj',section.splitlines()[0])
        assert {str(p.relative_to(build)).replace('\\','/') for p in objects}=={p.replace('\\','/') for p in found}
        libs=section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
        directory=out/compiler;directory.mkdir();exe=directory/'benchmark.exe';executables[compiler]=exe
        if compiler=='gcc':
            cc=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe');archive_name='liblqemu_checked_host.a';current=env
            cmd=[cc,'-std=c++20','-O3','-municode','-DNOMINMAX',*['-I'+str(p) for p in includes],source,'-o',exe,*objects,
                build/archive_name,*[v for v in libs if v!=archive_name]]
        else:
            current=vc_environment();cc=Path(shutil.which('cl',path=current['PATH']));archive_name='lqemu_checked_host.lib'
            cmd=[cc,'/nologo','/std:c++20','/EHsc','/O2','/MD','/DNOMINMAX',*['/I'+str(p) for p in includes],source,
                '/Fo'+str(directory)+'/', '/Fe'+str(exe),*objects,build/archive_name,*[v for v in libs if v!=archive_name]]
        inputs[str(cc)]=sha(cc);protected[str(build/archive_name)]=sha(build/archive_name)
        run(compiler+'-build',cmd,current)
    def case(compiler,name,firmware=elf,expected=0):
        body=run(name,[executables[compiler],library,descriptor,firmware,a.duration_ms,100,100000,0,0,4],expected=expected)
        if expected:
            assert 'before==warmup/(1000000000/hz)-1' in body;return
        row=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('checkedIrqBench=')))
        assert row['passed'] and row['interrupts']==100*a.duration_ms and row['affinityRestored'] and not row['profileEnabled']
        assert row['measuredVirtualNs']==a.duration_ms*1000000 and row['warmupNs']==100000000 and row['clockHz']==16000000
        return dict(compiler=compiler,name=name,**row)
    for compiler in ('gcc','msvc'):case(compiler,compiler+'-counter-negative',broken,1)
    power_before=subprocess.check_output(['powercfg','/getactivescheme']).decode(errors='replace');save(out/'power-before.json',dict(scheme=power_before))
    rows=[]
    for pair in range(a.pairs):
        for compiler in (('gcc','msvc') if pair%2==0 else ('msvc','gcc')):
            row=case(compiler,'pair-'+str(pair)+'-'+compiler);rows.append(dict(pair=pair,**row));save(out/'runs.json',rows)
    power_after=subprocess.check_output(['powercfg','/getactivescheme']).decode(errors='replace');assert power_before==power_after
    save(out/'power-after.json',dict(scheme=power_after));verify_native(native)
    for group in (inputs,protected):
        for path,digest in group.items():assert sha(path)==digest,path
    artifacts={str(exe):sha(exe) for exe in executables.values()}
    medians={c:statistics.median(r['achievedFactor'] for r in rows if r['compiler']==c) for c in ('gcc','msvc')}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,rows=rows,medians=medians,
        nativeProviderSha256=sha(library),firmwareSha256=sha(elf),descriptorSha256=sha(descriptor),environment=settings,
        interleaved=True,compilationDuringMeasurements=False,profilingInMeasurements=False,grantsChanged=False,hostFrequencyControlled=False,
        powerSchemePreserved=True,compilerJobs=1,testsSequential=True,historicalRegressionResolved=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,windows=len(rows),medians=medians)))


if __name__=='__main__':main()
