"""ATmega32U4 ADC electrical channels, IRQs and complete immediate regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('output',):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--engine',type=Path);p.add_argument('--build-base',type=Path);p.add_argument('--preflight-only',action='store_true');p.add_argument('--resume',action='store_true');a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=a.resume);inputs={};protected={};artifacts={};commands=[];runs=[];builds={};executables={};delta=[]
    resumed=0
    if a.resume:
        assert not (out/'report.json').exists()
        commands=json.loads((out/'commands.json').read_text(encoding='utf-8'))
        resumed=len(json.loads((out/'runs.json').read_text(encoding='utf-8')))
        for command in commands:assert sha(out/command['log'])==command['logSha256']
        for f in (out/'source').rglob('*'):
            if not f.is_file():continue
            relative=f.relative_to(out/'source')
            if sha(f)!=sha(ROOT/relative):
                assert relative.as_posix()=='engine/integration/qemu-static/test_avr_adc32u4_core.py',relative
                target=out/'resume-before'/relative;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,target)
        for compiler in ('gcc','msvc'):
            state=json.loads((out/compiler/'build-state.json').read_text(encoding='utf-8'))
            for f,h in state['objects'].items():assert sha(f)==h,f
    def load(path,digest=None):
        path=Path(path).resolve();h=sha(path)
        if digest:assert h==digest,path
        protected[str(path)]=h;return json.loads(path.read_text(encoding='utf-8'))
    indexes={}
    def bind(report,path):
        path=Path(path).resolve()
        if id(report) not in indexes:indexes[id(report)]={Path(f).resolve():h for g in ('inputs','tools','protected','artifacts','external') for f,h in report.get(g,{}).items()}
        index=indexes[id(report)]
        assert path in index and sha(path)==index[path],path;protected[str(path)]=index[path];return path
    manifest=load(ROOT/'docs/auditoria/execucao/r07-avr-timer4-core/manifesto.json');assert manifest['passed']
    old=load(manifest['reports']['core']['path'],manifest['reports']['core']['sha256'])
    previous_engine=load(manifest['reports']['engine']['path'],manifest['reports']['engine']['sha256'])
    engine_path=a.engine or Path(manifest['reports']['engine']['path']);engine=load(engine_path);assert engine['passed'] and engine['checkedExperiment']
    sdk_manifest=load(ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital/manifesto.json')
    framework=load(sdk_manifest['reports']['framework']['path'],sdk_manifest['reports']['framework']['sha256'])
    allowed={str(ROOT/n) for n in ('core/CMakeLists.txt','core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp','core/test/core/mcu/CheckedAvrGpioTest.cpp',
        'core/test/core/mcu/CheckedAvrTimerTest.cpp','core/test/core/mcu/CheckedAvrTimer1ContractTest.cpp','core/test/core/mcu/CheckedAvrTimer2ContractTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer3ContractTest.cpp','engine/tests/avr_arduino_probe.c','engine/cpu/avr/checked.c','engine/cpu/avr/adc.c','engine/cpu/avr/adc.h','core/test/core/mcu/CheckedAvrTimer4ContractTest.cpp')}
    for f,h in old['inputs'].items():
        if sha(f)==h:continue
        assert f in allowed,f;relative=Path(f).relative_to(ROOT);snapshot=Path(manifest['reports']['core']['path']).parent/'source'/relative;assert sha(snapshot)==h
        target=out/'before'/relative;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(snapshot,target);protected[str(target)]=h
        delta.append(dict(path=f,before=h,after=sha(f),snapshot=str(target)))
    names=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/cmake','core/CMakeLists.txt','engine/core','engine/cpu/include','engine/cpu/avr','engine/ip','engine/periph','engine/signal','engine/chips','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    names += ['core/test/core/mcu/CheckedAvrAdc32u4ContractTest.cpp','core/test/core/mcu/CheckedAvrAdc32u4Test.cpp','engine/tests/fixtures/avr_adc32u4_core.S','core/test/core/mcu/CheckedAvrTimer4ContractTest.cpp','core/test/core/mcu/CheckedAvrTimer4Test.cpp','engine/cpu/avr/timer4.c','engine/cpu/avr/timer4.h',
        'engine/tests/fixtures/avr_timer4_core.S','engine/tests/avr_arduino_probe.c','engine/tests/avr_adc_probe.c','engine/tests/avr_usart_probe.c',
        'engine/integration/qemu-static/test_avr_adc32u4_core.py','engine/integration/qemu-static/test_service_api.py']
    for n in sorted(set(names)):
        f=ROOT/n;inputs[str(f)]=sha(f);target=out/'source'/n;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,target)
    phase=a.build_base.resolve() if a.build_base else None;phase_delta=[]
    if phase:
        for f in (phase/'source').rglob('*'):
            if not f.is_file():continue
            relative=f.relative_to(phase/'source');protected[str(f)]=sha(f)
            if sha(ROOT/relative)==sha(f):continue
            assert relative.as_posix() in ('core/test/core/mcu/CheckedAvrTimer4ContractTest.cpp','core/test/core/mcu/CheckedAvrTimer4Test.cpp','engine/cpu/avr/timer4.c','engine/cpu/avr/timer4.h','engine/cpu/avr/checked.c','engine/cpu/avr/adc.c','engine/cpu/avr/adc.h','core/test/core/mcu/CheckedAvrAdc32u4ContractTest.cpp','core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp','engine/integration/qemu-static/test_avr_adc32u4_core.py'),relative
            phase_delta.append(dict(path=str(ROOT/relative),before=sha(f),after=sha(ROOT/relative),snapshot=str(f)))
    providers={c:bind(engine,Path(engine['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll') for c in ('gcc','msvc')}
    provider_map={Path(previous_engine['builds'][c]['path']).resolve()/'engine/lqemu-cpu-avr.dll':providers[c] for c in providers}
    env=dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(k)
    prefix='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;';env['PATH']=prefix+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,current=None,expected=0,timeout=180):
        current=current or env;cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=current['PATH']) or cmd[0];log=out/(name+'.log')
        prior=next((c for c in commands if c['name']==name),None)
        if prior:
            assert prior['command']==cmd and prior['expected']==expected and sha(log)==prior['logSha256'];return log.read_text(encoding='utf-8',errors='replace')
        start=datetime.now(timezone.utc).isoformat();wall=time.perf_counter()
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=current,stdout=file,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log),startedUtc=start,elapsedSeconds=time.perf_counter()-wall));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-6000:]);return log.read_text(encoding='utf-8',errors='replace')
    firmware={};channels=(0,1,4,5,6,7,8,9,10,11,12,13)
    for channel in channels:
        for free in (0,1):
            label=str(channel)+'-'+str(free);elf=out/('atmega32u4-adc-'+label+'.elf')
            run('firmware-'+label,['avr-gcc','-mmcu=atmega32u4','-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0','-DADC_CHANNEL='+str(channel),'-DADC_FREE='+str(free),ROOT/'engine/tests/fixtures/avr_adc32u4_core.S','-o',elf])
            run('own-listing-'+label,['avr-objdump','-d',elf]);artifacts[str(elf)]=sha(elf);firmware[channel,free]=elf
    targets={k:v for k,v in dict(timer1='checked_avr_timer1_test',timer2='checked_avr_timer1_test',timer3='checked_avr_timer1_test',contract='checked_avr_timer1_contract_test',
        timer2contract='checked_avr_timer2_contract_test',timer3contract='checked_avr_timer3_contract_test',timer0='checked_avr_timer_test',gpio='checked_avr_gpio_test',clock='checked_avr_clock_c_test',
        ctor='checked_avr_arduino_digital_test',adccontract='checked_avr_adc_contract_test',adcFree='checked_avr_adc_test',adcSingle='checked_avr_adc_test',arduino='checked_avr_adc_arduino_test',
        usartcontract='checked_avr_usart_contract_test',usart='checked_avr_usart_test',serial='checked_avr_usart_arduino_test',startup='checked_avr_arduino_digital_test',timer4contract='checked_avr_timer4_contract_test',timer4='checked_avr_timer4_test',adc32u4contract='checked_avr_adc32u4_contract_test',adc32u4='checked_avr_adc32u4_test').items()}
    for compiler in ('gcc','msvc'):
        current=vc_environment() if compiler=='msvc' else dict(env);current['PATH']=prefix+current['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=current['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=current['PATH'])
        for f in (cc,cxx):inputs[f]=sha(f)
        state=load(phase/compiler/'build-state.json') if phase else old['builds'][compiler];original=Path(state['path']);before=state['objects']
        for f,h in before.items():assert sha(f)==h,f;protected[f]=h
        directory=out/compiler;directory.mkdir(exist_ok=a.resume);build=directory/'build'
        if not a.resume:
            shutil.copytree(original,build,copy_function=shutil.copy2)
            (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));(build/'CMakeCache.txt').write_bytes(b'')
        run(compiler+'-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx,
            '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
            '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),'-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(sorted(set(targets.values())))],current,timeout=300)
        run(compiler+'-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],current,timeout=1800)
        objects={str(f):sha(f) for f in build.rglob('*.obj')};artifacts.update(objects);host=build/('liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib');artifacts[str(host)]=sha(host);artifacts[str(build/'compile_commands.json')]=sha(build/'compile_commands.json')
        executables[compiler]={k:build/(v+'.exe') for k,v in targets.items()}
        for exe in executables[compiler].values():artifacts[str(exe)]=sha(exe)
        same=sum((build/Path(f).relative_to(original)).is_file() and sha(build/Path(f).relative_to(original))==h for f,h in before.items())
        builds[compiler]=dict(path=str(build),referenceBuild=str(original),before=before,objects=objects,unchangedObjects=same,coreBuildFresh=False,hostArchive=str(host));save(directory/'build-state.json',builds[compiler])
        for name,source,models in [('probe','avr_arduino_probe.c',('prototype','gpio','timer0','timer1','timer2','timer4','adc','usart')),('library-probe','avr_adc_probe.c',('prototype','gpio','adc')),('serial-probe','avr_usart_probe.c',('prototype','gpio','usart'))]:
            exe=directory/(name+'.exe');sources=[ROOT/'engine/tests'/source,*[ROOT/('engine/cpu/avr/'+n+'.c') for n in models]]
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),*sources,'/Fo'+str(directory)+'/', '/Fe'+str(exe)] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ROOT/'engine/cpu/avr'),*sources,'-o',exe]
            run(compiler+'-'+name+'-build',cmd,current);artifacts[str(exe)]=sha(exe)
    def record(name,kind,body,epochs=0):
        if epochs:assert 'epochs=2' in body,name
        runs.append(dict(name=name,kind=kind,epochs=epochs,passed=True));save(out/'runs.json',runs)
    old_commands={r['name']:r for r in old['commands']};framework_state={}
    for compiler in ('gcc','msvc'):
        ex=executables[compiler];descriptor=engine_path.resolve().parent/'atmega32u4-16mhz-cpu.lqchip';bind(engine,descriptor)
        name=compiler+'-adc32u4-contract';body=run(name,[ex['adc32u4contract'],providers[compiler],descriptor,firmware[0,1]]);record(name,'adc32u4contract',body,2)
        for channel in channels:
            name=compiler+'-adc32u4-'+str(channel)+'-'+compiler+'-0-0-none-1';body=run(name,[ex['adc32u4'],providers[compiler],descriptor,firmware[channel,1],'0',0,'none',1,channel]);record(name,'adc32u4',body,2)
        if not a.preflight_only:
            for row in old['runs']:
                if row['kind']=='framework':continue
                cmd=list(old_commands[row['name']]['command'])
                if row['kind'] in ('libraryprobe','serialprobe'):
                    if Path(cmd[0]).resolve().parent!=(Path(manifest['reports']['core']['path']).parent/compiler).resolve():continue
                    cmd[0]=out/compiler/('library-probe.exe' if row['kind']=='libraryprobe' else 'serial-probe.exe')
                    for f in cmd[1:2]:bind(old,f)
                else:
                    if Path(cmd[0]).resolve().parent!=Path(old['builds'][compiler]['path']).resolve():continue
                    cmd[0]=ex[row['kind']];cmd[1]=provider_map[Path(cmd[1]).resolve()]
                    for f in cmd[2:4]:bind(old,f)
                name='regression-'+row['name'];body=run(name,cmd);record(name,row['kind'],body,row.get('epochs',0))
            for channel in channels:
                for provider_name,provider in providers.items():
                    for rate in (('1','1.5','2','2.5','3','0','switch') if channel in (0,13) else ('0',)):
                        for origin in (0,1000000000003):
                            for free,step in ((1,'before'),(1,'after'),(1,'none'),(0,'none')):
                                name=compiler+'-adc32u4-'+str(channel)+'-'+provider_name+'-'+rate+'-'+str(origin)+'-'+step+'-'+str(free)
                                if any(r['name']==name for r in runs):continue
                                body=run(name,[ex['adc32u4'],provider,descriptor,firmware[channel,free],rate,origin,step,free,channel]);record(name,'adc32u4',body,2)
        for model in ('atmega328p','atmega32u4'):
            f=framework['firmwares'][model];s=f['symbols'];name=compiler+'-'+model+'-framework-probe'
            body=run(name,[out/compiler/'probe.exe',bind(framework,f['binary']),model,*[s['avr_digital_'+n] for n in ('input_pin','output_pin','results')]],expected=0 if model=='atmega328p' else 1)
            if model=='atmega328p':assert 'startup entered:' in body and 'cycles=510 writes=2 results=1,0' in body
            else:assert 'pc=2096 ' in body and 'cycles=1205 ioAddress=0xd7' in body
            if model in framework_state:assert framework_state[model]==body
            framework_state[model]=body;record(name,'framework',body)
    for tool in ('cmake','ninja','avr-gcc','avr-objdump'):
        f=shutil.which(tool,path=env['PATH']);inputs[f]=sha(f)
    for group in (inputs,protected,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    counts={k:sum(r['kind']==k for r in runs) for k in sorted({r['kind'] for r in runs})}
    if not a.preflight_only:
        assert counts==dict(timer1=24,timer2=24,timer3=24,contract=4,timer2contract=2,timer3contract=2,timer0=16,gpio=4,clock=60,ctor=8,adccontract=2,adcFree=168,adcSingle=24,arduino=56,libraryprobe=2,framework=4,usartcontract=2,usart=56,serial=56,startup=56,serialprobe=2,timer4contract=2,timer4=224,adc32u4contract=2,adc32u4=768),counts
    save(out/'report.json',dict(passed=True,completeMatrix=not a.preflight_only,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,counts=counts,builds=builds,sourceDelta=delta,
        engineReport=str(engine_path.resolve()),engineSha256=sha(engine_path),frameworkState=framework_state,phaseDelta=phase_delta,coreBuildFresh=False,compilerJobs=2,testsSequential=True,executionsReused=resumed,
        physicalTimingCertified=False,performanceGainDemonstrated=False,fullAuditComplete=False));print('AVR ADC32U4/Core passed: '+str(out))


if __name__=='__main__':main()
