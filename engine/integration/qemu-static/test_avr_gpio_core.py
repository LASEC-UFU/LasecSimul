"""Fresh complete Core object graph: AVR GPIO electrical pins and Stop/Start.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import time
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('output','avr-gcc','avr-msvc','avr-manifest','arm-provider','eigen','json'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--compiler',choices=('gcc','msvc'),default='msvc')
    parser.add_argument('--jobs',type=int,default=8)
    parser.add_argument('--ipc',action='store_true')
    parser.add_argument('--timer0',action='store_true',help='Also exercise Timer0 firmware/IRQ/epochs in the Core')
    parser.add_argument('--clock-c',action='store_true',help='Also execute the own C fractional clock with avr-libc startup')
    parser.add_argument('--logic-c',action='store_true',help='Execute own C byte logic through the Core circuit and GPIO')
    parser.add_argument('--audio',action='store_true',help='Also verify native rational audio capture and retention')
    parser.add_argument('--ipc-encoding',action='store_true',help='Verify typed IPC serialization and wire-byte equivalence')
    parser.add_argument('--legacy-avr-provider',type=Path,help='Old provider without IRQ receipts; must be refused for Timer0')
    parser.add_argument('--reuse-build',type=Path,help='Reuse an isolated Core build; CMake/Ninja rebuild changed dependencies')
    parser.add_argument('--protected-manifest',type=Path)
    args=parser.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    accepted=json.loads(args.avr_manifest.read_text(encoding='utf-8'));assert accepted['passed']
    for library in (args.avr_gcc,args.avr_msvc):assert sha(library)==accepted['artifacts'][str(library.resolve())],library
    paths=set()
    for prefix in ('core/src','core/include','core/cmake','core/test','engine/core','engine/chips','engine/ip',
                   'engine/periph','engine/signal','engine/cpu/include','engine/cpu/avr','project/schema/block-library','test/core/simulation'):
        paths.update(p for p in (ROOT/prefix).rglob('*') if p.is_file() and p.suffix in ('.cpp','.hpp','.c','.h','.inc','.cmake','.json','.xml','.txt','.S'))
    paths.update(ROOT/name for name in ('core/CMakeLists.txt','engine/tools/compile_chip.py','engine/tests/fixtures/avr_gpio_core.S','engine/tests/fixtures/st_f411_core.S'))
    if args.timer0:paths.add(ROOT/'engine/tests/fixtures/avr_timer0_core.S')
    if args.clock_c:paths.add(ROOT/'engine/tests/fixtures/avr_clock_core.c')
    if args.logic_c:paths.add(ROOT/'engine/tests/fixtures/avr_logic_core.c')
    if args.audio:paths.add(ROOT/'devices/simulide-complex/audio_out.lsdevice')
    paths.add(Path(__file__).resolve());inputs={str(p):sha(p) for p in paths};save(out/'inputs.json',inputs)
    protected={}
    if args.protected_manifest:protected=json.loads(args.protected_manifest.read_text(encoding='utf-8'))['protected']
    for name,digest in protected.items():assert sha(name)==digest,name
    external={str(p.resolve()):sha(p) for p in (args.avr_gcc,args.avr_msvc,args.avr_manifest,args.arm_provider)}
    if args.legacy_avr_provider:external[str(args.legacy_avr_provider.resolve())]=sha(args.legacy_avr_provider)
    assert sha(args.arm_provider)=='38b1f70ed7f02cf2f94425bf1268f4b7c8bd1d06ce3948e24f3cdff41f422f27'
    dependencies={name:{str(p.relative_to(folder)):sha(p) for p in folder.rglob('*') if p.is_file() and '.git' not in p.parts}
                  for name,folder in (('eigen',args.eigen),('json',args.json))};save(out/'dependencies.json',dependencies)
    env=vc_environment() if args.compiler=='msvc' else dict(os.environ)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    cc=shutil.which('cl' if args.compiler=='msvc' else 'gcc',path=env['PATH']);cxx=cc if args.compiler=='msvc' else shutil.which('g++',path=env['PATH'])
    tools={str(Path(p).resolve()):sha(p) for p in (cc,cxx,*[shutil.which(name,path=env['PATH']) for name in ('avr-gcc','avr-objdump','avr-nm','arm-none-eabi-gcc')])}
    commands=[];artifacts={}
    def run(name,cmd,timeout=600):
        cmd=list(cmd);cmd[0]=shutil.which(cmd[0],path=env['PATH']) or cmd[0];start=time.monotonic()
        with (out/(name+'.log')).open('wb') as log:result=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=timeout)
        commands.append(dict(name=name,command=cmd,returncode=result.returncode,seconds=time.monotonic()-start));save(out/'commands.json',commands)
        assert result.returncode==0,name
    targets=['checked_avr_gpio_test','checked_f411_test']
    if args.timer0:targets.append('checked_avr_timer_test')
    if args.clock_c:targets.append('checked_avr_clock_c_test')
    if args.logic_c:targets.append('checked_avr_logic_c_test')
    if args.audio:targets+=['audio_out_test','audio_capture_test']
    if args.ipc_encoding:targets.append('ipc_response_encoding_test')
    if args.ipc:targets.append('checked_avr_ipc_test')
    build=args.reuse_build.resolve() if args.reuse_build else out/'build'
    reused_objects={}
    if args.reuse_build:
        assert (build/'CMakeCache.txt').is_file(),build
        reused_objects={str(p):sha(p) for p in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
        save(out/'reused-common-objects-before.json',reused_objects)
    run('configure',['cmake','-S',str(ROOT/'core'),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx,'-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(args.eigen.resolve()),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(args.json.resolve()),'-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)])
    run('build',['cmake','--build',str(build),'--target','checked_mcu_campaign','--parallel',str(args.jobs)],1800)
    if args.ipc_encoding:
        run('ipc-response-encoding',[str(build/'ipc_response_encoding_test.exe')])
        artifacts[str(build/'ipc_response_encoding_test.exe')]=sha(build/'ipc_response_encoding_test.exe')
    for model in ('atmega328p','atmega32u4'):
        descriptor=out/(model+'.lqchip');elf=out/(model+'.elf')
        run(model+'-descriptor',[sys.executable,str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/('engine/chips/'+model+'-16mhz-cpu.xml')),'--format','3','--output',str(descriptor)])
        run(model+'-firmware',['avr-gcc','-mmcu='+model,'-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0',str(ROOT/'engine/tests/fixtures/avr_gpio_core.S'),'-o',str(elf)])
        run(model+'-own-disassembly',['avr-objdump','-d',str(elf)])
        artifacts.update({str(p):sha(p) for p in (descriptor,elf)})
    provider=args.avr_gcc if args.compiler=='gcc' else args.avr_msvc
    cross=args.avr_msvc if args.compiler=='gcc' else args.avr_gcc
    cases=[]
    for model in ('atmega328p','atmega32u4'):
        for rate in ('1','1.5','2','2.5','3','0','switch'):
            for origin in ('0','123456789'):
                name=model+'-'+rate+'-'+origin
                run(name,[str(build/'checked_avr_gpio_test.exe'),str(provider.resolve()),str(out/(model+'.lqchip')),str(out/(model+'.elf')),rate,origin],90);cases.append(name)
        name=model+'-cross';run(name,[str(build/'checked_avr_gpio_test.exe'),str(cross.resolve()),str(out/(model+'.lqchip')),str(out/(model+'.elf')),'0','123456789'],90);cases.append(name)
    timer_cases=[]
    if args.timer0:
        for model in ('atmega328p','atmega32u4'):
            for mode in (0,2,3,7):
                elf=out/(model+'-timer-'+str(mode)+'.elf')
                run(model+'-timer-'+str(mode)+'-firmware',['avr-gcc','-mmcu='+model,'-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0','-DTIMER_MODE='+str(mode),str(ROOT/'engine/tests/fixtures/avr_timer0_core.S'),'-o',str(elf)])
                run(model+'-timer-'+str(mode)+'-own-disassembly',['avr-objdump','-d',str(elf)])
                artifacts[str(elf)]=sha(elf)
                for rate in ('1','1.5','2','2.5','3','0','switch'):
                    for origin in ('0','123456789'):
                        name=model+'-timer-'+str(mode)+'-'+rate+'-'+origin
                        run(name,[str(build/'checked_avr_timer_test.exe'),str(provider.resolve()),str(out/(model+'.lqchip')),str(elf),rate,origin,str(mode),'2','normal'],90);timer_cases.append(name)
                for scenario in ('cross','rc'):
                    name=model+'-timer-'+str(mode)+'-'+scenario
                    run(name,[str(build/'checked_avr_timer_test.exe'),str((cross if scenario=='cross' else provider).resolve()),str(out/(model+'.lqchip')),str(elf),'0','123456789',str(mode),'2','normal' if scenario=='cross' else 'rc'],90);timer_cases.append(name)
            bad=out/(model+'-timer-bad.elf')
            run(model+'-timer-bad-firmware',['avr-gcc','-mmcu='+model,'-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0','-DBAD_TIMER',str(ROOT/'engine/tests/fixtures/avr_timer0_core.S'),'-o',str(bad)])
            artifacts[str(bad)]=sha(bad)
            name=model+'-timer-bad';run(name,[str(build/'checked_avr_timer_test.exe'),str(provider.resolve()),str(out/(model+'.lqchip')),str(bad),'0','123456789','2','2','bad'],90);timer_cases.append(name)
            if args.legacy_avr_provider:
                name=model+'-timer-legacy';run(name,[str(build/'checked_avr_timer_test.exe'),str(args.legacy_avr_provider.resolve()),str(out/(model+'.lqchip')),str(out/(model+'-timer-2.elf')),'0','123456789','2','2','legacy'],90);timer_cases.append(name)
        artifacts[str(build/'checked_avr_timer_test.exe')]=sha(build/'checked_avr_timer_test.exe')
    clock_cases=[]
    if args.clock_c:
        driver=shutil.which('avr-gcc',path=env['PATH'])
        for model in ('atmega328p','atmega32u4'):
            for name in ('crt'+model+'.o','libgcc.a','libc.a','device-specs/specs-'+model):
                path=Path(subprocess.check_output([driver,'-mmcu='+model,'-print-file-name='+name],env=env,text=True).strip());assert path.is_file();tools[str(path.resolve())]=sha(path)
            elf=out/(model+'-clock-c.elf')
            run(model+'-clock-c-firmware',['avr-gcc','-mmcu='+model,'-Os',str(ROOT/'engine/tests/fixtures/avr_clock_core.c'),'-o',str(elf)])
            run(model+'-clock-c-symbols',['avr-nm','-n',str(elf)])
            symbols={line.split()[-1]:int(line.split()[0],16) for line in (out/(model+'-clock-c-symbols.log')).read_text().splitlines() if len(line.split())==3}
            for name in ('main','clock_ms','__vector_'+('23' if model=='atmega32u4' else '16')):
                run(model+'-clock-c-own-'+name,['avr-objdump','-d','--disassemble='+name,str(elf)])
            artifacts[str(elf)]=sha(elf)
            for rate in ('1','1.5','2','2.5','3','0','switch'):
                for origin in ('0','123456789'):
                    name=model+'-clock-c-'+rate+'-'+origin
                    run(name,[str(build/'checked_avr_clock_c_test.exe'),str(provider.resolve()),str(out/(model+'.lqchip')),str(elf),rate,origin,str(symbols['milliseconds']),str(symbols['fraction'])],90);clock_cases.append(name)
            name=model+'-clock-c-cross';run(name,[str(build/'checked_avr_clock_c_test.exe'),str(cross.resolve()),str(out/(model+'.lqchip')),str(elf),'0','123456789',str(symbols['milliseconds']),str(symbols['fraction'])],90);clock_cases.append(name)
        artifacts[str(build/'checked_avr_clock_c_test.exe')]=sha(build/'checked_avr_clock_c_test.exe')
    logic_cases=[]
    if args.logic_c:
        for model in ('atmega328p','atmega32u4'):
            elf=out/(model+'-logic-core.elf')
            run(model+'-logic-c-firmware',['avr-gcc','-mmcu='+model,'-Os',str(ROOT/'engine/tests/fixtures/avr_logic_core.c'),'-o',str(elf)])
            run(model+'-logic-c-symbols',['avr-nm','-n',str(elf)])
            symbols={line.split()[2]:int(line.split()[0],16) for line in (out/(model+'-logic-c-symbols.log')).read_text().splitlines() if len(line.split())==3}
            assert symbols['inputs']==0x800100 and symbols['results']==0x800102
            run(model+'-logic-c-own-disassembly',['avr-objdump','-d','--disassemble=transform',str(elf)])
            disassembly=(out/(model+'-logic-c-own-disassembly.log')).read_text()
            for mnemonic in ('and','or','eor','andi','ori','com','swap'):assert re.search(r'\t'+mnemonic+r'\s',disassembly),mnemonic
            artifacts[str(elf)]=sha(elf)
            for rate in ('1','1.5','2','2.5','3','0','switch'):
                for origin in ('0','123456789'):
                    name=model+'-logic-c-'+rate+'-'+origin
                    run(name,[str(build/'checked_avr_logic_c_test.exe'),str(provider.resolve()),str(out/(model+'.lqchip')),str(elf),rate,origin,str(symbols['results'])],90);logic_cases.append(name)
            name=model+'-logic-c-cross';run(name,[str(build/'checked_avr_logic_c_test.exe'),str(cross.resolve()),str(out/(model+'.lqchip')),str(elf),'0','123456789',str(symbols['results'])],90);logic_cases.append(name)
        artifacts[str(build/'checked_avr_logic_c_test.exe')]=sha(build/'checked_avr_logic_c_test.exe')
    audio_cases=[]
    if args.audio:
        run('audio-unit',[str(build/'audio_out_test.exe')])
        for sample_rate in ('44100','48000'):
            for rate in ('1','1.5','2','2.5','3','0','switch'):
                for origin in ('0','123456789'):
                    name='audio-'+sample_rate+'-'+rate+'-'+origin
                    run(name,[str(build/'audio_capture_test.exe'),rate,sample_rate,origin],90);audio_cases.append(name)
        artifacts.update({str(p):sha(p) for p in (build/'audio_out_test.exe',build/'audio_capture_test.exe')})
    descriptor=out/'stm32f411ce.lqchip';firmware=out/'f411.elf'
    ipc_cases=[]
    if args.ipc:
        for model in ('atmega328p','atmega32u4'):
            for rate in ('1','1.5','2','2.5','3','0','switch'):
                name='ipc-'+model+'-'+rate
                run(name,[str(build/'checked_avr_ipc_test.exe'),str(provider.resolve()),str(out/(model+'.lqchip')),str(out/(model+'.elf')),rate],90);ipc_cases.append(name)
            name='ipc-'+model+'-cross';run(name,[str(build/'checked_avr_ipc_test.exe'),str(cross.resolve()),str(out/(model+'.lqchip')),str(out/(model+'.elf')),'0'],90);ipc_cases.append(name)
        artifacts[str(build/'checked_avr_ipc_test.exe')]=sha(build/'checked_avr_ipc_test.exe')
    run('arm-descriptor',[sys.executable,str(ROOT/'engine/tools/compile_chip.py'),str(ROOT/'engine/chips/stm32f411ce.xml'),'--format','3','--output',str(descriptor)])
    run('arm-firmware',['arm-none-eabi-gcc','-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,--build-id=none,-Ttext=0x08000000,-e,reset',str(ROOT/'engine/tests/fixtures/st_f411_core.S'),'-o',str(firmware)])
    for rate in ('1','1.5','2','2.5','3','0'):
        for mode in ('service','exclusive'):
            run('f411-'+mode+'-'+rate,[str(build/'checked_f411_test.exe'),str(args.arm_provider.resolve()),str(descriptor),str(firmware),rate,mode],90)
    artifacts.update({str(p):sha(p) for p in (descriptor,firmware,build/'checked_avr_gpio_test.exe',build/'checked_f411_test.exe')})
    for name,digest in {**inputs,**external,**tools,**artifacts,**protected}.items():assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,compiler=args.compiler,coreFreshBuild=not bool(args.reuse_build),build=str(build),
        reusedCommonObjectsBefore=reused_objects,unchangedReusedCommonObjects=sum(sha(p)==h for p,h in reused_objects.items()),
        inputs=inputs,external=external,tools=tools,
        artifacts=artifacts,protected=protected,commands=commands,avrCases=cases,avrEpochs=2*len(cases),
        ipcCases=ipc_cases,ipcEpochs=2*len(ipc_cases),timerCases=timer_cases,timerEpochs=2*len(timer_cases),clockCases=clock_cases,clockEpochs=2*len(clock_cases),
        logicCases=logic_cases,logicEpochs=2*len(logic_cases),audioCases=audio_cases,audioEpochs=2*len(audio_cases),armCases=12,boardAcceptance=False))
    print(json.dumps(dict(passed=True,output=str(out),compiler=args.compiler,avrEpochs=2*len(cases))))


if __name__=='__main__':main()
