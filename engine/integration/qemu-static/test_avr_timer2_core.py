"""Timer2 circuits plus selected prior AVR oracles through normal Core builds.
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
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('engine','output'):p.add_argument('--'+n,type=Path,required=True)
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
    package=ROOT/'docs/auditoria/execucao/r07-avr-timer3-core';manifest=load(package/'manifesto.json');assert manifest['passed']
    previous={k:load(v['path'],v['sha256']) for k,v in manifest['reports'].items() if k in ('core','engine')}
    sdk=load(ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital/manifesto.json')
    framework=load(sdk['reports']['framework']['path'],sdk['reports']['framework']['sha256'])
    assert framework['compiled'] and not framework['sdkPatched'] and not framework['libraryEntry'] and not framework['frameworkStartupAccepted']
    allowed={str(ROOT/n) for n in ('core/CMakeLists.txt','core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp',
        'core/test/core/mcu/CheckedAvrGpioTest.cpp','core/test/core/mcu/CheckedAvrTimerTest.cpp',
        'core/test/core/mcu/CheckedAvrTimer1ContractTest.cpp','core/test/core/mcu/CheckedAvrTimer1Test.cpp','engine/tests/avr_arduino_probe.c')}
    for f,h in previous['core']['inputs'].items():
        if sha(f)==h:continue
        assert f in allowed,f;relative=Path(f).relative_to(ROOT)
        snapshot=Path(manifest['reports']['core']['path']).parent/'source'/relative;assert sha(snapshot)==h
        target=out/'before'/relative;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(snapshot,target)
        protected[str(snapshot)]=h;delta.append(dict(path=f,before=h,after=sha(f),snapshot=str(target)))
    names=subprocess.check_output(['git','ls-files','core/src','core/include','core/test','core/cmake','core/CMakeLists.txt',
        'engine/core','engine/cpu/include','engine/cpu/avr','engine/ip','engine/periph','engine/signal','engine/chips','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    names+=['core/test/core/mcu/CheckedAvrTimer2ContractTest.cpp','engine/cpu/avr/timer2.c','engine/cpu/avr/timer2.h',
        'engine/tests/fixtures/avr_timer2_core.S','engine/tests/avr_arduino_probe.c','engine/integration/qemu-static/test_avr_timer2_core.py',
        'engine/integration/qemu-static/test_service_api.py']
    for n in sorted(set(names)):
        f=ROOT/n;inputs[str(f)]=sha(f);target=out/'source'/n;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,target)
    providers={};provider_map={};old_providers={}
    for c in ('gcc','msvc'):
        providers[c]=bind(engine,Path(engine['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll')
        old_providers[c]=(Path(previous['engine']['builds'][c]['path'])/'engine/lqemu-cpu-avr.dll').resolve();provider_map[old_providers[c]]=providers[c]
    env=dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(k)
    prefix='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;';env['PATH']=prefix+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,current=None,expected=0,timeout=180):
        current=current or env;cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=current['PATH']) or cmd[0];log=out/(name+'.log')
        prior=next((c for c in commands if c['name']==name),None)
        if prior:
            assert prior['command']==cmd and prior['expected']==expected and sha(log)==prior['logSha256']
            return log.read_text(encoding='utf-8',errors='replace')
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=current,stdout=file,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-6000:]);return log.read_text(encoding='utf-8',errors='replace')
    firmware={}
    for mode in (0,1,2):
        elf=out/('atmega328p-timer2-'+str(mode)+'.elf')
        run('firmware-'+str(mode),['avr-gcc','-mmcu=atmega328p','-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0','-DTIMER2_MODE='+str(mode),ROOT/'engine/tests/fixtures/avr_timer2_core.S','-o',elf])
        run('own-listing-'+str(mode),['avr-objdump','-d',elf]);artifacts[str(elf)]=sha(elf);firmware[mode]=elf
    targets=dict(timer1='checked_avr_timer1_test',timer3='checked_avr_timer1_test',contract='checked_avr_timer1_contract_test',
        timer3contract='checked_avr_timer3_contract_test',timer2contract='checked_avr_timer2_contract_test',timer0='checked_avr_timer_test',
        gpio='checked_avr_gpio_test',clock='checked_avr_clock_c_test',ctor='checked_avr_arduino_digital_test')
    for compiler in ('gcc','msvc'):
        current=vc_environment() if compiler=='msvc' else dict(env);current['PATH']=prefix+current['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=current['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=current['PATH'])
        for tool in (cc,cxx):inputs[tool]=sha(tool)
        original=Path(previous['core']['builds'][compiler]['path']);before=previous['core']['builds'][compiler]['objects']
        for f,h in before.items():assert sha(f)==h,f;protected[f]=h
        directory=out/compiler;directory.mkdir();build=directory/'build';shutil.copytree(original,build,copy_function=shutil.copy2)
        cache=build/'CMakeCache.txt';cache.rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));cache.write_bytes(b'')
        run(compiler+'-configure',['cmake','-S',ROOT/'core','-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,
            '-DCMAKE_CXX_COMPILER='+cxx,'-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
            '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(sorted(set(targets.values())))],current,timeout=300)
        run(compiler+'-build',['cmake','--build',build,'--target','checked_mcu_campaign','--parallel','2'],current,timeout=1800)
        objects={str(f):sha(f) for f in build.rglob('*.obj')};artifacts.update(objects)
        host=build/('liblqemu_checked_host.a' if compiler=='gcc' else 'lqemu_checked_host.lib');artifacts[str(host)]=sha(host)
        artifacts[str(build/'compile_commands.json')]=sha(build/'compile_commands.json')
        executables[compiler]={k:build/(v+'.exe') for k,v in targets.items()}
        for exe in executables[compiler].values():artifacts[str(exe)]=sha(exe)
        unchanged=sum((build/Path(f).relative_to(original)).is_file() and sha(build/Path(f).relative_to(original))==h for f,h in before.items())
        builds[compiler]=dict(path=str(build),referenceBuild=str(original),before=before,objects=objects,unchangedObjects=unchanged,
            coreBuildFresh=False,hostArchive=str(host),adapterRebuilt=True,modelAdded=True,clientsBuiltByCMake=True)
        save(directory/'build-state.json',builds[compiler])
        probe=directory/'probe.exe';sources=[ROOT/'engine/tests/avr_arduino_probe.c',*[ROOT/('engine/cpu/avr/'+n+'.c') for n in ('prototype','gpio','timer0','timer1','timer2')]]
        cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),*sources,'/Fo'+str(directory)+'/', '/Fe'+str(probe)] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ROOT/'engine/cpu/avr'),*sources,'-o',probe]
        run(compiler+'-probe-build',cmd,current);artifacts[str(probe)]=sha(probe)
    def record(name,kind,body,epochs=0):
        if epochs:assert 'epochs=2' in body,name
        runs.append(dict(name=name,kind=kind,epochs=epochs,passed=True));save(out/'runs.json',runs)
    old_commands={r['name']:r for r in previous['core']['commands']}
    for compiler in ('gcc','msvc'):
        ex=executables[compiler]
        descriptor=Path(a.engine).resolve().parent/'atmega328p-16mhz-cpu.lqchip'
        ref=next(f for f in previous['core']['protected'] if Path(f).name==descriptor.name);h=previous['core']['protected'][ref];assert sha(descriptor)==h;protected[str(descriptor)]=h
        name=compiler+'-timer2-contract';body=run(name,[ex['timer2contract'],providers[compiler],descriptor,firmware[2]]);assert 'PSRASY=separate' in body;record(name,'timer2contract',body)
        # Run one complete interrupt circuit per mode before the regressions.
        # These exact processes are the matching cells of the matrix below.
        for mode,first_flag in ((0,512),(1,16320),(2,1152)):
            name=compiler+'-timer2-mode'+str(mode)+'-'+compiler+'-0-0'
            run(name,[ex['timer1'],providers[compiler],descriptor,firmware[mode],'0',0,mode,first_flag,2])
        for row in previous['core']['runs']:
            if row['kind']=='framework':continue
            cmd=list(old_commands[row['name']]['command'])
            if Path(cmd[0]).resolve().parent!=Path(previous['core']['builds'][compiler]['path']).resolve():continue
            kind=row['kind']
            if kind=='timer1' and (cmd[4]!='0' or Path(cmd[1]).resolve()!=old_providers[compiler]):continue
            if kind=='timer3' and cmd[4]!='0':continue
            cmd[0]=ex[kind];cmd[1]=provider_map[Path(cmd[1]).resolve()]
            for f in cmd[2:4]:bind(previous['core'],f)
            name='regression-'+row['name'];body=run(name,cmd);record(name,kind,body,row.get('epochs',0))
        for mode,first_flag in ((0,512),(1,16320),(2,1152)):
            for provider_name,provider in providers.items():
                for rate in ('1','1.5','2','2.5','3','0','switch'):
                    for origin in (0,1000000000003):
                        name=compiler+'-timer2-mode'+str(mode)+'-'+provider_name+'-'+rate+'-'+str(origin)
                        body=run(name,[ex['timer1'],provider,descriptor,firmware[mode],rate,origin,mode,first_flag,2]);assert 'AVR Timer2/Core:' in body;record(name,'timer2',body,2)
        for model in ('atmega328p','atmega32u4'):
            f=framework['firmwares'][model];binary=bind(framework,f['binary']);s=f['symbols'];name=compiler+'-'+model+'-framework-probe'
            body=run(name,[out/compiler/'probe.exe',binary,model,*[s['avr_digital_'+k] for k in ('input_pin','output_pin','results')]],expected=1)
            m=re.search(r'pc=(\d+) opcode=(0x[0-9a-f]+) status=(-?\d+) cycles=(\d+) ioAddress=(0x[0-9a-f]+) writes=(\d+) results=(\d+),(\d+)',body);assert m
            pc,opcode,status,cycles,address,writes,first,second=[int(v,0) for v in m.groups()];assert status<0 and not writes and [first,second]==[165,165]
            before=previous['core']['frameworkAfter'][model]
            if model=='atmega32u4':assert dict(pc=pc,opcode=opcode,cycles=cycles,ioAddress=address)==before
            else:assert cycles>before['cycles'] and address!=before['ioAddress']
            gate=dict(pc=pc,opcode=opcode,cycles=cycles,ioAddress=address)
            if model in gates:assert gates[model]==gate
            gates[model]=gate;record(name,'framework',body)
    counts={k:sum(r['kind']==k for r in runs) for k in ('timer1','timer3','contract','timer3contract','timer2contract','timer0','gpio','clock','ctor','timer2','framework')}
    assert counts==dict(timer1=24,timer3=24,contract=4,timer3contract=2,timer2contract=2,timer0=16,gpio=4,clock=60,ctor=8,timer2=168,framework=4),counts
    for tool in ('cmake','ninja','avr-gcc','avr-objdump'):
        f=shutil.which(tool,path=env['PATH']);assert f;inputs[f]=sha(f)
    avr=Path(shutil.which('avr-gcc',path=env['PATH']))
    for n in ('io.h','iom328p.h','iom32u4.h','sfr_defs.h','common.h','portpins.h'):
        f=avr.parent.parent/'avr/include/avr'/n;inputs[str(f)]=sha(f)
    for group in (inputs,protected,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,counts=counts,builds=builds,
        sourceDelta=delta,frameworkBefore=previous['core']['frameworkAfter'],frameworkAfter=gates,originalFirmwareUnchanged=True,
        coreBuildFresh=False,compilerJobs=2,testsSequential=True,executionsReused=0,frameworkStartupAccepted=False,
        physicalTimingCertified=False,performanceGainDemonstrated=False,fullAuditComplete=False))
    print('AVR Timer2/Core passed: '+str(out))


if __name__=='__main__':main()
