"""Cross-compiler AVR experiment, portable suite and branch mutation gate.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,os,shutil,subprocess,json
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    own=[ROOT/n for n in ('engine/cpu/avr/prototype.c','engine/cpu/avr/prototype.h','engine/tests/avr_prototype_test.c','engine/tests/avr_block_test.c','engine/tests/avr_memory_test.c','engine/CMakeLists.txt')]+[Path(__file__).resolve()]
    own.append(ROOT/'engine/tests/avr_stack_test.c')
    own.append(ROOT/'engine/tests/avr_irq_test.c')
    own.append(ROOT/'engine/tests/avr_profile_test.c')
    own.extend(ROOT/name for name in ('engine/tests/avr_immediate_test.c','engine/tests/avr_firmware_test.c','engine/tests/fixtures/avr_sum.c'))
    own.extend(ROOT/name for name in ('engine/tests/avr_startup_isa_test.c','engine/tests/avr_crt_test.c','engine/tests/fixtures/avr_crt.c'))
    own.extend(ROOT/name for name in ('engine/cpu/avr/gpio.c','engine/cpu/avr/gpio.h','engine/tests/avr_gpio_test.c','engine/tests/avr_gpio_firmware_test.c','engine/tests/fixtures/avr_gpio.c'))
    inputs={str(x):sha(x) for x in own}
    toolenv=dict(os.environ);toolenv['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+toolenv['PATH']
    driver='C:/SourceCode/tools/msys64/ucrt64/bin/avr-gcc.exe'
    tools=[Path('C:/SourceCode/tools/msys64/ucrt64/bin')/(name+'.exe') for name in ('avr-gcc','avr-objcopy','avr-objdump')]
    for name in ('cc1','as','ld'):
        value=subprocess.check_output([driver,'-print-prog-name='+name],env=toolenv,text=True).strip();path=Path(value)
        if not path.is_file():path=Path(shutil.which(value,path=toolenv['PATH']))
        tools.append(path)
    for model in ('atmega328p','atmega32u4'):
        tools.append(Path(subprocess.check_output([driver,'-print-file-name=device-specs/specs-'+model],env=toolenv,text=True).strip()))
        for name in ('crt'+model+'.o','libgcc.a','libc.a'):
            tools.append(Path(subprocess.check_output([driver,'-mmcu='+model,'-print-file-name='+name],env=toolenv,text=True).strip()))
    inputs.update({str(x.resolve()):sha(x) for x in tools})
    save(a.output/'inputs.json',inputs);commands=[];artifacts={}
    def run(name,cmd,env,expected=0):
        with (a.output/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected));save(a.output/'commands.json',commands);assert r.returncode==expected,name
    for compiler in ('gcc','msvc'):
        d=a.output/compiler;d.mkdir();env=vc_environment() if compiler=='msvc' else dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        cc=shutil.which('cl',path=env['PATH']) if compiler=='msvc' else 'C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe'
        def compile(test,source,name,gpio=None):
            exe=d/(name+'.exe');files=[str(source),str(gpio or ROOT/'engine/cpu/avr/gpio.c'),str(ROOT/('engine/tests/'+test+'.c'))];inc=str(ROOT/'engine/cpu/avr')
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+inc,*files,'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+inc,*files,'-o',str(exe)]
            run(compiler+'-'+name+'-build',cmd,env);return exe
        for test in ('avr_prototype_test','avr_block_test','avr_memory_test','avr_stack_test','avr_irq_test','avr_profile_test','avr_immediate_test','avr_startup_isa_test','avr_gpio_test'):
            exe=compile(test,own[0],test);run(compiler+'-'+test,[str(exe)],env)
        exe=compile('avr_firmware_test',own[0],'firmware')
        for model in ('atmega328p','atmega32u4'):
            elf=d/(model+'.elf');binary=d/(model+'.bin')
            run(compiler+'-'+model+'-guest',['C:/SourceCode/tools/msys64/ucrt64/bin/avr-gcc.exe','-mmcu='+model,'-Os','-nostdlib','-Wl,-e,entry','-Wl,-Ttext=0',str(ROOT/'engine/tests/fixtures/avr_sum.c'),'-o',str(elf)],env)
            run(compiler+'-'+model+'-disassembly',['C:/SourceCode/tools/msys64/ucrt64/bin/avr-objdump.exe','-d',str(elf)],env)
            run(compiler+'-'+model+'-binary',['C:/SourceCode/tools/msys64/ucrt64/bin/avr-objcopy.exe','-O','binary','-j','.text',str(elf),str(binary)],env)
            run(compiler+'-'+model+'-firmware',[str(exe),model,str(binary)],env)
            artifacts.update({str(x):sha(x) for x in (exe,elf,binary)})
        exe=compile('avr_gpio_firmware_test',own[0],'gpio-firmware')
        for model in ('atmega328p','atmega32u4'):
            elf=d/(model+'-gpio.elf');binary=d/(model+'-gpio.bin')
            run(compiler+'-'+model+'-gpio-guest',[driver,'-mmcu='+model,'-Os',str(ROOT/'engine/tests/fixtures/avr_gpio.c'),'-o',str(elf)],env)
            run(compiler+'-'+model+'-gpio-binary',['C:/SourceCode/tools/msys64/ucrt64/bin/avr-objcopy.exe','-O','binary',str(elf),str(binary)],env)
            run(compiler+'-'+model+'-gpio',[str(exe),model,str(binary)],env)
            artifacts.update({str(x):sha(x) for x in (exe,elf,binary)})
        exe=compile('avr_crt_test',own[0],'crt')
        for model in ('atmega328p','atmega32u4'):
            elf=d/(model+'-crt.elf');binary=d/(model+'-crt.bin')
            run(compiler+'-'+model+'-crt-guest',[driver,'-mmcu='+model,'-Os',str(ROOT/'engine/tests/fixtures/avr_crt.c'),'-o',str(elf)],env)
            run(compiler+'-'+model+'-crt-disassembly',['C:/SourceCode/tools/msys64/ucrt64/bin/avr-objdump.exe','-d',str(elf)],env)
            run(compiler+'-'+model+'-crt-binary',['C:/SourceCode/tools/msys64/ucrt64/bin/avr-objcopy.exe','-O','binary',str(elf),str(binary)],env)
            run(compiler+'-'+model+'-crt',[str(exe),model,str(binary)],env)
            artifacts.update({str(x):sha(x) for x in (exe,elf,binary)})
        variant=d/'bad-cost.c';text=own[0].read_text(encoding='utf-8');anchor='if(branch)cost=taken?2:1;';assert text.count(anchor)==1
        variant.write_text(text.replace(anchor,'if(branch)cost=taken?3:1;'),encoding='utf-8')
        exe=compile('avr_block_test',variant,'negative');run(compiler+'-negative',[str(exe)],env,1)
        variant=d/'bad-lpm.c';anchor='next.r[op==0x95c8?0:d]=flash[z];';assert text.count(anchor)==1
        variant.write_text(text.replace(anchor,'next.r[op==0x95c8?0:d]=flash[z/2];'),encoding='utf-8')
        exe=compile('avr_memory_test',variant,'negative-memory');run(compiler+'-negative-memory',[str(exe)],env,1)
        variant=d/'bad-stack.c';anchor='(uint8_t)(value>>8)';assert text.count(anchor)==1
        variant.write_text(text.replace(anchor,'(uint8_t)value'),encoding='utf-8')
        exe=compile('avr_stack_test',variant,'negative-stack');run(compiler+'-negative-stack',[str(exe)],env,1)
        variant=d/'bad-irq-delay.c';anchor='next.irq_delay=1;';assert text.count(anchor)==2
        variant.write_text(text.replace(anchor,'next.irq_delay=0;'),encoding='utf-8')
        exe=compile('avr_irq_test',variant,'negative-irq');run(compiler+'-negative-irq',[str(exe)],env,1)
        variant=d/'bad-immediate.c';anchor='b=immediate?r:s->r[r];';assert text.count(anchor)==1
        variant.write_text(text.replace(anchor,'b=immediate?(r&15):s->r[r];'),encoding='utf-8')
        exe=compile('avr_immediate_test',variant,'negative-immediate');run(compiler+'-negative-immediate',[str(exe)],env,1)
        variant=d/'bad-compare.c';anchor='if(!compare)next.r[d]=result;';assert text.count(anchor)==1
        variant.write_text(text.replace(anchor,'next.r[d]=result;'),encoding='utf-8')
        exe=compile('avr_startup_isa_test',variant,'negative-compare');run(compiler+'-negative-compare',[str(exe)],env,1)
        variant=d/'bad-gpio.c';gpio=ROOT/'engine/cpu/avr/gpio.c';text_gpio=gpio.read_text(encoding='utf-8');anchor='g->port[p]^=value;';assert text_gpio.count(anchor)==1
        variant.write_text(text_gpio.replace(anchor,'g->port[p]=value;'),encoding='utf-8')
        exe=compile('avr_gpio_test',own[0],'negative-gpio',variant);run(compiler+'-negative-gpio',[str(exe)],env,1)
        variant=d/'bad-io-yield.c';anchor='out.io=true;break;';assert text.count(anchor)==1
        variant.write_text(text.replace(anchor,'out.io=true;'),encoding='utf-8')
        exe=compile('avr_gpio_test',variant,'negative-io');run(compiler+'-negative-io',[str(exe)],env,1)
        build=a.output/('build-'+compiler)
        run(compiler+'-configure',['cmake','-S',str(ROOT/'engine'),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc],env)
        run(compiler+'-build',['cmake','--build',str(build),'-j','8'],env)
        run(compiler+'-ctest',['ctest','--test-dir',str(build),'--output-on-failure'],env)
    for n,h in inputs.items():assert sha(n)==h,n
    for n,h in artifacts.items():assert sha(n)==h,n
    save(a.output/'report.json',dict(passed=True,inputs=inputs,commands=commands,negativeControls=16,artifacts=artifacts,productionBackend=False))
    print(json.dumps(dict(passed=True,output=str(a.output))))
if __name__=='__main__':main()
