"""Timer1 IRQ circuits and prior AVR regressions with a rebuilt adapter overlay.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment
from link_avr_timer1_core import build_clients


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--engine',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={};protected={};artifacts={};commands=[];runs=[];executables={}
    def load(path):
        path=Path(path).resolve();protected[str(path)]=sha(path);return json.loads(path.read_text(encoding='utf-8'))
    engine=load(a.engine);assert engine['passed'] and engine['checkedExperiment'];providers={}
    for compiler in ('gcc','msvc'):
        library=Path(engine['builds'][compiler]['path'])/'engine/lqemu-cpu-avr.dll';assert sha(library)==engine['artifacts'][str(library)];providers[compiler]=library;protected[str(library)]=sha(library)
    corpus=load(ROOT/'docs/auditoria/execucao/r02-windows-firmware-corpus/manifesto.json')
    clock={c:load(corpus['reports'][c]['path']) for c in ('gcc','msvc')}
    ctor_package=load(ROOT/'docs/auditoria/execucao/r07-avr-construtores-cpp/manifesto.json');ctor=load(ctor_package['reports']['circuit']['path'])
    assert sha(ctor_package['reports']['circuit']['path'])==ctor_package['reports']['circuit']['sha256']
    sdk_package=load(ROOT/'docs/auditoria/execucao/r07-avr-arduino-digital/manifesto.json');framework=load(sdk_package['reports']['framework']['path'])
    assert sha(sdk_package['reports']['framework']['path'])==sdk_package['reports']['framework']['sha256']
    for f in (Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py',ROOT/'engine/integration/qemu-static/link_avr_timer1_core.py',ROOT/'engine/tests/fixtures/avr_timer1_core.S',ROOT/'engine/tests/avr_arduino_probe.c',ROOT/'engine/cpu/avr/timer1.h',ROOT/'core/CMakeLists.txt'):inputs[str(f)]=sha(f)
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,cmd,current=None,expected=0,timeout=180):
        cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=(current or env)['PATH']) or cmd[0];log=out/(name+'.log')
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=current or env,stdout=file,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,(name,log.read_text(errors='replace')[-5000:]);return log.read_text(encoding='utf-8',errors='replace')
    firmware={}
    for model in ('atmega328p','atmega32u4'):
        firmware[model]={}
        for mode in (0,1,4):
            elf=out/(model+'-timer1-'+str(mode)+'.elf')
            run(model+'-firmware-'+str(mode),['avr-gcc','-mmcu='+model,'-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0','-DTIMER1_MODE='+str(mode),ROOT/'engine/tests/fixtures/avr_timer1_core.S','-o',elf])
            run(model+'-own-listing-'+str(mode),['avr-objdump','-d',elf]);artifacts[str(elf)]=sha(elf);firmware[model][mode]=elf
    for compiler in ('gcc','msvc'):
        current=vc_environment() if compiler=='msvc' else dict(env);current['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+current['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=current['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=current['PATH'])
        for tool in (cc,cxx):inputs[tool]=sha(tool)
        directory=out/compiler;directory.mkdir();executables[compiler]=build_clients(compiler,directory,cc,cxx,current,run,inputs,protected,artifacts)
        probe=directory/'probe.exe';sources=[ROOT/'engine/tests/avr_arduino_probe.c',*[ROOT/('engine/cpu/avr/'+n+'.c') for n in ('prototype','gpio','timer0','timer1')]]
        for file in sources:inputs[str(file)]=sha(file)
        cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/D_CRT_SECURE_NO_WARNINGS','/I'+str(ROOT/'engine/cpu/avr'),*sources,'/Fo'+str(directory)+'/', '/Fe'+str(probe)] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ROOT/'engine/cpu/avr'),*sources,'-o',probe]
        run(compiler+'-probe-build',cmd,current);artifacts[str(probe)]=sha(probe)
    first_flags={0:152,1:4104,4:2360}
    for compiler in ('gcc','msvc'):
        ex=executables[compiler]
        for model in ('atmega328p','atmega32u4'):
            descriptor=Path(a.engine).resolve().parent/(model+'-16mhz-cpu.lqchip');protected[str(descriptor)]=sha(descriptor)
            name=compiler+'-'+model+'-contract';run(name,[ex['contract'],providers[compiler],descriptor,firmware[model][4]]);runs.append(dict(name=name,kind='contract',passed=True))
            for mode in (0,1,4):
                chosen=providers if mode==4 else {compiler:providers[compiler]}
                rates=('1','1.5','2','2.5','3','0','switch') if mode==4 else ('1','0') if mode==1 else ('0',)
                for provider_name,provider in chosen.items():
                    for rate in rates:
                        for origin in (0,1000000000003):
                            name=compiler+'-'+model+'-mode'+str(mode)+'-'+provider_name+'-'+rate+'-'+str(origin)
                            body=run(name,[ex['timer1'],provider,descriptor,firmware[model][mode],rate,origin,mode,first_flags[mode]])
                            assert 'epochs=2 IRQs=' in body;runs.append(dict(name=name,kind='timer1',mode=mode,epochs=2,passed=True))
            name=compiler+'-'+model+'-legacy-adapter'
            body=run(name,[ex['legacy'],providers[compiler],descriptor,firmware[model][4],'0',0,4,2360],expected=1)
            assert 'component->firmwareRunning() && component->health()==PluginHealthStatus::Ok' in body;runs.append(dict(name=name,kind='negative',passed=True))
            f=ctor['firmwares'][model];s=f['symbols'];elf=Path(f['elf']);assert sha(elf)==ctor['artifacts'][str(elf)];protected[str(elf)]=sha(elf)
            for origin in (0,1000000000003):
                name=compiler+'-'+model+'-ctor-'+str(origin)
                body=run(name,[ex['ctor'],providers[compiler],descriptor,elf,'0',origin,*[s['avr_digital_'+k] for k in ('input_pin','output_pin','results')],s['avr_ctor_cookie'],s['avr_ctor_calls']])
                assert 'constructor=109 indirectCalls=2' in body;runs.append(dict(name=name,kind='ctor',epochs=2,passed=True))
            f=framework['firmwares'][model];s=f['symbols'];binary=Path(f['binary']);assert sha(binary)==framework['artifacts'][str(binary)];protected[str(binary)]=sha(binary)
            name=compiler+'-'+model+'-framework-probe'
            body=run(name,[out/compiler/'probe.exe',binary,model,*[s['avr_digital_'+k] for k in ('input_pin','output_pin','results')]],expected=1)
            expected='ioAddress=0xb1' if model=='atmega328p' else 'ioAddress=0x91';assert expected in body and 'writes=0 results=165,165' in body
            runs.append(dict(name=name,kind='framework',passed=True))
        # Re-link the unchanged prior oracles to the new adapter; firmware and
        # descriptors stay pinned. No old executable is copied into these runs.
        for case in clock[compiler]['commands']:
            if not case['name'].startswith('avr-'):continue
            cmd=list(case['command']);cmd[0]=ex['clock'];cmd[1]=providers[compiler]
            for f in (Path(cmd[2]),Path(cmd[3])):
                expected=clock[compiler]['protected'].get(str(f)) or clock[compiler]['artifacts'].get(str(f));assert expected and sha(f)==expected;protected[str(f)]=expected
            name=compiler+'-clock-'+case['name'];run(name,cmd);runs.append(dict(name=name,kind='clock',epochs=2,passed=True))
        save(out/'runs.json',runs)
    counts={k:sum(row['kind']==k for row in runs) for k in ('timer1','contract','negative','ctor','framework','clock')}
    assert counts==dict(timer1=136,contract=4,negative=4,ctor=8,framework=4,clock=60),counts
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,runs=runs,counts=counts,
        executables={c:{k:str(v) for k,v in e.items()} for c,e in executables.items()},compilerJobs=2,testsSequential=True,
        coreCommonRecompiled=False,adapterRebuilt=True,modelRebuilt=True,clientsRebuilt=True,oldAdapterExcluded=True,frameworkStartupAccepted=False,fullAuditComplete=False))
    print('AVR Timer1/Core passed: '+str(out))


if __name__=='__main__':main()
