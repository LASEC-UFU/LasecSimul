"""Build original Arduino AVR 1.8.8 for Uno/Leonardo, without SDK patches.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
from test_service_api import ROOT, sha, save

SDK_COMMIT='86df345b3cf46754a5db38fb983ec2808ce31303'


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--sdk',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--sketch',type=Path,default=ROOT/'engine/tests/fixtures/avr_arduino_digital.cpp')
    p.add_argument('--symbol-prefix',choices=('digital','adc','uart','clock'),default='digital')
    p.add_argument('--define',action='append',default=[],help='Sketch-only macro, NAME or NAME=integer')
    p.add_argument('--library-entry',action='store_true');p.add_argument('--circuit',action='store_true');a=p.parse_args()
    assert not a.circuit or a.library_entry
    assert all(re.fullmatch(r'[A-Za-z_][A-Za-z_0-9]*(?:=[0-9]+)?',value) for value in a.define)
    assert subprocess.check_output(['git','-C',str(a.sdk),'rev-parse','HEAD'],text=True).strip()==SDK_COMMIT
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);sdk=out/'sdk';sdk.mkdir()
    raw=subprocess.check_output(['git','-C',str(a.sdk),'archive',SDK_COMMIT,'cores/arduino','variants/standard','variants/leonardo','boards.txt','platform.txt'])
    upstream={}
    with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
        for member in archive.getmembers():
            target=(sdk/member.name).resolve();assert target.is_relative_to(sdk) and (member.isfile() or member.isdir())
            if member.isdir():target.mkdir(parents=True,exist_ok=True)
            else:
                target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(archive.extractfile(member).read());upstream[str(target)]=sha(target)
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    tools={name:Path(shutil.which('avr-'+name,path=env['PATH'])) for name in ('gcc','g++','gcc-ar','nm','readelf','objcopy','objdump')}
    sketch=a.sketch.resolve();assert sketch.is_file() and sketch.is_relative_to(ROOT)
    inputs={str(f):sha(f) for f in [Path(__file__).resolve(),sketch,ROOT/'engine/integration/qemu-static/test_service_api.py',*tools.values()]}
    commands=[];artifacts={};firmwares={}
    def run(name,cmd):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==0,name
        return log.read_text(encoding='utf-8',errors='replace')
    for model,variant,board in [('atmega328p','standard','UNO'),('atmega32u4','leonardo','LEONARDO')]:
        directory=out/model;directory.mkdir();core=sdk/'cores/arduino'
        flags=['-mmcu='+model,'-DF_CPU=16000000L','-DARDUINO=10819','-DARDUINO_ARCH_AVR','-DARDUINO_AVR_'+board,
            '-Os','-flto','-ffunction-sections','-fdata-sections','-I'+str(core),'-I'+str(sdk/'variants'/variant)]
        if model=='atmega32u4':flags+=['-DUSB_VID=0x2341','-DUSB_PID=0x8036','-DUSB_MANUFACTURER="Arduino LLC"','-DUSB_PRODUCT="Arduino Leonardo"']
        sources=sorted([*core.glob('*.c'),*core.glob('*.cpp'),*core.glob('*.S')]);objects=[]
        for index,source in enumerate(sources):
            obj=directory/(source.name+'.o');cpp=source.suffix=='.cpp'
            language=['-std=gnu++11','-fpermissive','-fno-exceptions','-fno-threadsafe-statics'] if cpp else ['-std=gnu11'] if source.suffix=='.c' else ['-x','assembler-with-cpp']
            run(model+'-core-'+str(index),[tools['g++' if cpp else 'gcc'],*flags,*language,'-c',source,'-o',obj]);objects.append(obj)
        library=directory/'core.a';run(model+'-archive',[tools['gcc-ar'],'rcs',library,*objects])
        client=directory/'sketch.o'
        run(model+'-sketch',[tools['g++'],*flags,'-std=gnu++11',*(['-DLQ_AVR_LIBRARY_ENTRY'] if a.library_entry else []),*(['-DLQ_AVR_LIBRARY_LOOP'] if a.circuit else []),*['-D'+value for value in a.define],'-c',sketch,'-o',client])
        elf=directory/'firmware.elf';binary=directory/'firmware.bin'
        run(model+'-link',[tools['g++'],*flags,'-Wl,--gc-sections','-Wl,-Map,'+str(directory/'firmware.map'),client,library,'-lm','-o',elf])
        symbol_text=run(model+'-symbols',[tools['nm'],'-n',elf]);symbols={}
        for line in symbol_text.splitlines():
            match=re.fullmatch(r'([0-9a-fA-F]+)\s+\w\s+(avr_digital_\w+|avr_adc_\w+|avr_ctor_\w+|avr_uart_\w+|avr_clock_\w+)',line)
            if match:symbols[match[2]]=int(match[1],16)
        required={'avr_digital_input_pin','avr_digital_output_pin','avr_digital_results'} if a.symbol_prefix=='digital' else {'avr_'+a.symbol_prefix+'_results','avr_'+a.symbol_prefix+'_count'}
        assert required<=set(symbols)
        if sketch.name=='avr_arduino_ctor.cpp':
            assert {'avr_ctor_cookie','avr_ctor_calls'}<=set(symbols)
            own=run(model+'-own-loop',[tools['objdump'],'-d','--disassemble=loop',elf])
            assert len(re.findall(r'\ticall\s*$',own,flags=re.M))==2
        run(model+'-headers',[tools['readelf'],'-h','-l',elf]);run(model+'-binary',[tools['objcopy'],'-O','binary',elf,binary])
        for file in [*objects,library,client,elf,binary,directory/'firmware.map']:artifacts[str(file)]=sha(file)
        firmwares[model]=dict(elf=str(elf),binary=str(binary),symbols=symbols,coreSources=len(sources),originalSdkMain=not a.library_entry)
    for file,h in {**inputs,**upstream,**artifacts}.items():assert sha(file)==h,file
    save(out/'report.json',dict(compiled=True,sdkCommit=SDK_COMMIT,sdkVersion='1.8.8',sdkPatched=False,
        libraryEntry=a.library_entry,circuit=a.circuit,symbolPrefix=a.symbol_prefix,sketchDefines=a.define,frameworkStartupAccepted=False,inputs=inputs,upstream=upstream,artifacts=artifacts,commands=commands,firmwares=firmwares))
    print('Arduino AVR built: '+str(out))


if __name__=='__main__':main()
