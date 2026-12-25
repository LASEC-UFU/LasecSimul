"""Electrical AVR ADC IRQs, original analogRead and selected timer regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import uuid
import time
from datetime import datetime,timezone
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('engine','library','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--build-base',type=Path,help='Resume in copies after verified circuit-test or runner-only corrections')
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={};protected={};artifacts={};commands=[];runs=[];builds={};executables={};gates={};delta=[]
    def load(path,digest=None):
        path=Path(path).resolve();h=sha(path)
        if digest:assert h==digest,path
        protected[str(path)]=h;return json.loads(path.read_text(encoding='utf-8'))
    def bind(report,path):
        path=Path(path).resolve();index={Path(f).resolve():h for g in ('inputs','tools','protected','artifacts','external') for f,h in report.get(g,{}).items()}
        assert path in index and sha(path)==index[path],path;protected[str(path)]=index[path];return path
    engine=load(a.engine);assert engine['passed'] and engine['checkedExperiment']
    package=ROOT/'docs/auditoria/execucao/r07-avr-timer2-core';manifest=load(package/'manifesto.json');assert manifest['passed']
    previous={k:load(v['path'],v['sha256']) for k,v in manifest['reports'].items() if k in ('core','engine')}
    sdk=load(ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital/manifesto.json')
    framework=load(sdk['reports']['framework']['path'],sdk['reports']['framework']['sha256'])
    assert framework['compiled'] and not framework['sdkPatched'] and not framework['libraryEntry'] and not framework['frameworkStartupAccepted']
    library=load(a.library);assert library['compiled'] and not library['sdkPatched'] and library['libraryEntry'] and library['circuit'] and library['symbolPrefix']=='adc'
    assert library['sdkCommit']=='86df345b3cf46754a5db38fb983ec2808ce31303'
    for group in ('inputs','upstream','artifacts'):
        for f,h in library[group].items():assert sha(f)==h,f
    lib=library['firmwares']['atmega328p'];lib_elf=bind(library,lib['elf']);lib_binary=bind(library,lib['binary']);symbols=lib['symbols']
    phase=a.build_base.resolve() if a.build_base else None;phase_delta=[]
    if phase:
        for f in (phase/'source').rglob('*'):
            if not f.is_file():continue
            relative=f.relative_to(phase/'source');protected[str(f)]=sha(f)
            if sha(ROOT/relative)==sha(f):continue
            assert relative.as_posix() in ('core/test/core/mcu/CheckedAvrAdcTest.cpp','core/test/core/mcu/CheckedAvrAdcContractTest.cpp','engine/cpu/avr/adc.c','engine/cpu/avr/adc.h','engine/integration/qemu-static/test_avr_adc_core.py'),relative
            phase_delta.append(dict(path=str(ROOT/relative),before=sha(f),after=sha(ROOT/relative),snapshot=str(f)))
    allowed={str(ROOT/n) for n in ('core/CMakeLists.txt','core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp',
        'core/test/core/mcu/CheckedAvrGpioTest.cpp','core/test/core/mcu/CheckedAvrTimerTest.cpp','core/test/core/mcu/CheckedAvrTimer1ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer2ContractTest.cpp','engine/tests/avr_arduino_probe.c')}
    for f,h in previous['core']['inputs'].items():
        if sha(f)==h:continue
        assert f in allowed,f;relative=Path(f).relative_to(ROOT);snapshot=Path(manifest['reports']['core']['path']).parent/'source'/relative;assert sha(snapshot)==h
        target=out/'before'/relative;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(snapshot,target);protected[str(snapshot)]=h
        delta.append(dict(path=f,before=h,after=sha(f),snapshot=str(target)))
    names=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/cmake','core/CMakeLists.txt',
        'engine/core','engine/cpu/include','engine/cpu/avr','engine/ip','engine/periph','engine/signal','engine/chips','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    names += ['core/test/core/mcu/CheckedAvrAdcContractTest.cpp','core/test/core/mcu/CheckedAvrAdcTest.cpp','core/test/core/mcu/CheckedAvrAdcArduinoTest.cpp',
        'engine/cpu/avr/adc.c','engine/cpu/avr/adc.h','engine/tests/fixtures/avr_adc_core.S','engine/tests/fixtures/avr_arduino_adc.cpp',
        'engine/tests/avr_arduino_probe.c','engine/tests/avr_adc_probe.c','engine/integration/qemu-static/test_avr_adc_core.py','engine/integration/qemu-static/test_service_api.py']
    for n in sorted(set(names)):
        f=ROOT/n;inputs[str(f)]=sha(f);target=out/'source'/n;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,target)
    providers={};provider_map={}
    for c in ('gcc','msvc'):
        providers[c]=bind(engine,Path(engine['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll')
        old=(Path(previous['engine']['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll').resolve();provider_map[old]=providers[c]
    env=dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(k)
    prefix='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;';env['PATH']=prefix+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,current=None,expected=0,timeout=180):
        current=current or env;cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=current['PATH']) or cmd[0];log=out/(name+'.log')
        prior=next((c for c in commands if c['name']==name),None)
        if prior:
            assert prior['command']==cmd and prior['expected']==expected and sha(log)==prior['logSha256'];return log.read_text(encoding='utf-8',errors='replace')
        started=datetime.now(timezone.utc).isoformat();wall=time.perf_counter()
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=current,stdout=file,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log),startedUtc=started,elapsedSeconds=time.perf_counter()-wall));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-6000:]);return log.read_text(encoding='utf-8',errors='replace')
    firmware={}
    for free in (0,1):
        elf=out/('atmega328p-adc-'+str(free)+'.elf')
        run('firmware-'+str(free),['avr-gcc','-mmcu=atmega328p','-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0','-DADC_FREE='+str(free),ROOT/'engine/tests/fixtures/avr_adc_core.S','-o',elf])
        run('own-listing-'+str(free),['avr-objdump','-d',elf]);artifacts[str(elf)]=sha(elf);firmware[free]=elf
    targets=dict(timer1='checked_avr_timer1_test',timer2='checked_avr_timer1_test',timer3='checked_avr_timer1_test',contract='checked_avr_timer1_contract_test',
        timer2contract='checked_avr_timer2_contract_test',timer3contract='checked_avr_timer3_contract_test',timer0='checked_avr_timer_test',gpio='checked_avr_gpio_test',
        clock='checked_avr_clock_c_test',ctor='checked_avr_arduino_digital_test',adccontract='checked_avr_adc_contract_test',adc='checked_avr_adc_test',arduino='checked_avr_adc_arduino_test')
    for compiler in ('gcc','msvc'):
        current=vc_environment() if compiler=='msvc' else dict(env);current['PATH']=prefix+current['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=current['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=current['PATH'])
        for tool in (cc,cxx):inputs[tool]=sha(tool)
        origin=load(phase/compiler/'build-state.json') if phase else previous['core']['builds'][compiler]
        original=Path(origin['path']);before=origin['objects']
        for f,h in before.items():assert sha(f)==h,f;protected[f]=h
        directory=out/compiler;directory.mkdir();build=directory/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
        cache=build/'CMakeCache.txt';cache.rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));cache.write_bytes(b'')
        run(compiler+'-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx,
            '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
            '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),'-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(sorted(set(targets.values())))],current,timeout=300)
        run(compiler+'-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],current,timeout=1800)
        objects={str(f):sha(f) for f in build.rglob('*.obj')};artifacts.update(objects)
        host=build/('liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib');artifacts[str(host)]=sha(host);artifacts[str(build/'compile_commands.json')]=sha(build/'compile_commands.json')
        executables[compiler]={k:build/(v+'.exe') for k,v in targets.items()}
        for exe in executables[compiler].values():artifacts[str(exe)]=sha(exe)
        unchanged=sum((build/Path(f).relative_to(original)).is_file() and sha(build/Path(f).relative_to(original))==h for f,h in before.items())
        builds[compiler]=dict(path=str(build),referenceBuild=str(original),before=before,objects=objects,unchangedObjects=unchanged,coreBuildFresh=False,
            hostArchive=str(host),adapterRebuilt=True,modelAdded=True,clientsBuiltByCMake=True);save(directory/'build-state.json',builds[compiler])
        for name,source,models in [('probe','avr_arduino_probe.c',('prototype','gpio','timer0','timer1','timer2','adc')),('library-probe','avr_adc_probe.c',('prototype','gpio','adc'))]:
            exe=directory/(name+'.exe');sources=[ROOT/'engine/tests'/source,*[ROOT/('engine/cpu/avr/'+n+'.c') for n in models]]
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),*sources,'/Fo'+str(directory)+'/', '/Fe'+str(exe)] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ROOT/'engine/cpu/avr'),*sources,'-o',exe]
            run(compiler+'-'+name+'-build',cmd,current);artifacts[str(exe)]=sha(exe)
    def record(name,kind,body,epochs=0):
        if epochs:assert 'epochs=2' in body,name
        runs.append(dict(name=name,kind=kind,epochs=epochs,passed=True));save(out/'runs.json',runs)
    old_commands={r['name']:r for r in previous['core']['commands']}
    def adc_name(c,free,provider,rate,origin,step):return c+'-adc-'+('free' if free else 'single')+'-'+provider+'-'+rate+'-'+str(origin)+'-'+step
    for compiler in ('gcc','msvc'):
        ex=executables[compiler];descriptor=Path(a.engine).resolve().parent/'atmega328p-16mhz-cpu.lqchip'
        ref=next(f for f in previous['core']['protected'] if Path(f).name==descriptor.name);h=previous['core']['protected'][ref];assert sha(descriptor)==h;protected[str(descriptor)]=h
        name=compiler+'-adc-contract';body=run(name,[ex['adccontract'],providers[compiler],descriptor,firmware[1]]);assert 'sample=1799 completion=3271' in body;record(name,'adccontract',body)
        for free in (0,1):
            name=adc_name(compiler,free,compiler,'0',0,'after');run(name,[ex['adc'],providers[compiler],descriptor,firmware[free],'0',0,'after',free])
        name=compiler+'-arduino-'+compiler+'-0-0';run(name,[ex['arduino'],providers[compiler],descriptor,lib_elf,'0',0,symbols['avr_adc_results'],symbols['avr_adc_count']])
        name=compiler+'-library-probe';body=run(name,[out/compiler/'library-probe.exe',lib_binary,symbols['avr_adc_results'],symbols['avr_adc_count']]);assert 'calls=4 codes=102,256,512,819' in body;record(name,'libraryprobe',body)
        for row in previous['core']['runs']:
            if row['kind']=='framework':continue
            cmd=list(old_commands[row['name']]['command'])
            if Path(cmd[0]).resolve().parent!=Path(previous['core']['builds'][compiler]['path']).resolve():continue
            kind=row['kind']
            if kind=='timer2' and cmd[4]!='0':continue
            cmd[0]=ex[kind];cmd[1]=provider_map[Path(cmd[1]).resolve()]
            for f in cmd[2:4]:bind(previous['core'],f)
            name='regression-'+row['name'];body=run(name,cmd);record(name,kind,body,row.get('epochs',0))
        for free in (0,1):
            chosen=providers if free else {compiler:providers[compiler]};rates=('1','1.5','2','2.5','3','0','switch') if free else ('1','0')
            for provider_name,provider in chosen.items():
                for rate in rates:
                    for origin in (0,1000000000003):
                        for step in ('before','after','none'):
                            name=adc_name(compiler,free,provider_name,rate,origin,step)
                            body=run(name,[ex['adc'],provider,descriptor,firmware[free],rate,origin,step,free]);assert 'firstSample=1808 firstIRQ=3280' in body;record(name,'adcFree' if free else 'adcSingle',body,2)
        for provider_name,provider in providers.items():
            for rate in ('1','1.5','2','2.5','3','0','switch'):
                for origin in (0,1000000000003):
                    name=compiler+'-arduino-'+provider_name+'-'+rate+'-'+str(origin)
                    body=run(name,[ex['arduino'],provider,descriptor,lib_elf,rate,origin,symbols['avr_adc_results'],symbols['avr_adc_count']]);assert 'originalSDK=1.8.8 entry=own' in body;record(name,'arduino',body,2)
        for model in ('atmega328p','atmega32u4'):
            f=framework['firmwares'][model];binary=bind(framework,f['binary']);s=f['symbols'];name=compiler+'-'+model+'-framework-probe'
            body=run(name,[out/compiler/'probe.exe',binary,model,*[s['avr_digital_'+k] for k in ('input_pin','output_pin','results')]],expected=1)
            m=re.search(r'pc=(\d+) opcode=(0x[0-9a-f]+) status=(-?\d+) cycles=(\d+) ioAddress=(0x[0-9a-f]+) writes=(\d+) results=(\d+),(\d+)',body);assert m
            pc,opcode,status,cycles,address,writes,first,second=[int(v,0) for v in m.groups()];assert status<0 and not writes and [first,second]==[165,165]
            before=previous['core']['frameworkAfter'][model];gate=dict(pc=pc,opcode=opcode,cycles=cycles,ioAddress=address)
            if model=='atmega32u4':assert gate==before
            else:assert cycles>before['cycles'] and address!=before['ioAddress']
            if model in gates:assert gates[model]==gate
            gates[model]=gate;record(name,'framework',body)
    counts={k:sum(r['kind']==k for r in runs) for k in ('timer1','timer2','timer3','contract','timer2contract','timer3contract','timer0','gpio','clock','ctor','adccontract','adcFree','adcSingle','arduino','libraryprobe','framework')}
    assert counts==dict(timer1=24,timer2=24,timer3=24,contract=4,timer2contract=2,timer3contract=2,timer0=16,gpio=4,clock=60,ctor=8,adccontract=2,adcFree=168,adcSingle=24,arduino=56,libraryprobe=2,framework=4),counts
    for tool in ('cmake','ninja','avr-gcc','avr-objdump'):
        f=shutil.which(tool,path=env['PATH']);assert f;inputs[f]=sha(f)
    avr=Path(shutil.which('avr-gcc',path=env['PATH']))
    for n in ('io.h','iom328p.h','iom32u4.h','sfr_defs.h','common.h','portpins.h'):
        f=avr.parent.parent/'avr/include/avr'/n;inputs[str(f)]=sha(f)
    for group in (inputs,protected,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,counts=counts,builds=builds,sourceDelta=delta,
        libraryReport=str(a.library.resolve()),librarySha256=sha(a.library),frameworkBefore=previous['core']['frameworkAfter'],frameworkAfter=gates,originalFirmwareUnchanged=True,
        phaseDelta=phase_delta,compilationOrigin=str(phase) if phase else None,coreBuildFresh=False,compilerJobs=2,testsSequential=True,executionsReused=0,frameworkStartupAccepted=False,physicalTimingCertified=False,performanceGainDemonstrated=False,fullAuditComplete=False))
    print('AVR ADC/Core passed: '+str(out))


if __name__=='__main__':main()
