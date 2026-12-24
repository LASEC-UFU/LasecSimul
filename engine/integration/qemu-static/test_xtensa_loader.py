#!/usr/bin/env python3
"""Compile direct Xtensa ELF fixtures and exercise the real Core cold loader.

GCC/MSVC output plans must agree byte-for-byte. Plans feed a separate native
TCG execution campaign; they are test artifacts, not a product image format.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time
from test_service_api import ROOT,sha,save,vc_environment
from checked_firmware_fixtures import fixtures


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--toolchain',type=Path,required=True)
    args=parser.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    sdk=Path('C:/SourceCode/tools/msys64/ucrt64/bin')
    prefix=str(sdk)+os.pathsep+'C:/Program Files/CMake/bin'+os.pathsep
    env=dict(os.environ,PATH=prefix+os.environ['PATH']);commands=[]
    paths=[Path(__file__).resolve(),ROOT/'engine/tools/compile_chip.py',
        ROOT/'engine/tests/fixtures/xtensa_direct.S',ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c',
        ROOT/'engine/chips/include/lqemu/chip.h',ROOT/'engine/chips/include/lqemu/chip_cpu.h',
        ROOT/'core/src/mcu/CheckedFirmware.hpp',ROOT/'core/src/mcu/CheckedFirmwareLoader.hpp',
        ROOT/'core/src/mcu/lqemu/CheckedFirmwareLoader.cpp',ROOT/'core/test/core/mcu/CheckedFirmwareLoaderTest.cpp',
        ROOT/'engine/core/src/memory.c',ROOT/'engine/core/src/chip_memory.c',
        ROOT/'engine/core/include/lqemu/memory.h',ROOT/'engine/core/include/lqemu/chip_memory.h',ROOT/'engine/cpu/include/lqemu/cpu.h']
    inputs={str(p):sha(p) for p in paths};artifacts={}

    def run(name,command,environment=env,cwd=ROOT):
        started=time.monotonic();result=subprocess.run([str(x) for x in command],cwd=cwd,env=environment,
            stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
        log=out/(name+'.log');log.write_bytes(result.stdout)
        commands.append(dict(command=[str(x) for x in command],cwd=str(cwd),returncode=result.returncode,
            elapsedSeconds=time.monotonic()-started,log=log.name,logSha256=sha(log)))
        assert not result.returncode,(name,result.stdout[-3500:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    def descriptor(name,model,architecture,code,data,hz=160000000,priority=0,irqs=26,version=3,alias=False):
        xml=out/(name+'.xml');binary=out/(name+'.lqchip')
        xml.write_text('<chip version="1" name="'+name+'"><cpu model="'+model+'" architecture="'+architecture+
            '" reset-hz="'+str(hz)+'" irq-lines="'+str(irqs)+'" priority-bits="'+str(priority)+'"/>'+
            '<clocks><clock name="CPU" reset-hz="'+str(hz)+'"/></clocks><memories>'+
            '<memory name="iram" kind="ram" base="'+hex(code)+'" size="4096" access="rx"/>'+
            '<memory name="data" kind="ram" base="'+hex(data)+'" size="4096" access="rw"/>'+
            ('<memory name="data-alias" kind="alias" alias-of="data" base="'+hex(data+4096)+'" size="4096" access="rw"/>' if alias else '')+
            '</memories><peripherals><peripheral name="TEST" ip="fixture" version="1" base="0x70000000" size="4096" clock="CPU"/></peripherals></chip>',encoding='utf-8')
        run(name+'-descriptor',[sys.executable,ROOT/'engine/tools/compile_chip.py',xml,'--format',version,'--output',binary])
        artifacts[str(xml)]=sha(xml);artifacts[str(binary)]=sha(binary);return binary

    arm=out/'arm.lqchip';run('arm-descriptor',[sys.executable,ROOT/'engine/tools/compile_chip.py',ROOT/'engine/chips/stm32f405.xml','--format',3,'--output',arm])
    arm_cases=fixtures(out/'arm-fixtures',arm);old=json.loads(arm_cases['manifest'].read_text());cases=old['cases']
    programs=[]
    for model,architecture,code,data,hz in [('esp32-lx6','xtensa-lx6',0x40080000,0x3ffb0000,160000000),
                                          ('esp32s3-lx7','xtensa-lx7',0x40378000,0x3fc88000,240000000)]:
        chip='esp32' if model=='esp32-lx6' else 'esp32s3'
        desc=descriptor(chip,model,architecture,code,data,hz)
        tools={tool:args.toolchain.resolve()/('xtensa-'+chip+'-elf-'+tool+'.exe') for tool in ('as','ld','nm','objdump')}
        for tool in tools.values():inputs[str(tool)]=sha(tool)
        for odd in (False,True):
            name=chip+('-odd' if odd else '-even');obj=out/(name+'.obj');elf=out/(name+'.elf');ld=out/(name+'.ld')
            definitions=(['--defsym','ODD_ENTRY=1'] if odd else [])+(['--defsym','LQEMU_S3=1'] if chip=='esp32s3' else [])
            run(name+'-assemble',[tools['as'],'--no-transform',*definitions,'-o',obj,ROOT/'engine/tests/fixtures/xtensa_direct.S'])
            ld.write_text('ENTRY(_start)\nPHDRS { code PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }\nSECTIONS {\n'+
                '. = '+hex(code)+'; .text : { *(.literal .literal.*) *(.text .text.*) } :code\n'+
                '. = '+hex(data)+'; .data : { *(.data .data.*) } :data\n.bss (NOLOAD) : { *(.bss .bss.*) } :data\n}\n')
            run(name+'-link',[tools['ld'],'-T',ld,'-o',elf,obj])
            symbols=run(name+'-symbols',[tools['nm'],'-n',elf]);run(name+'-disassembly',[tools['objdump'],'-d',elf])
            values={n:int(a,16) for a,n in re.findall(r'^([0-9a-fA-F]+)\s+\S\s+(\S+)\s*$',symbols,re.M)}
            assert bool(values['_start']&1)==odd
            raw=elf.read_bytes();ph=struct.unpack_from('<I',raw,28)[0]
            headers=[struct.unpack_from('<IIIIIIII',raw,ph+i*32) for i in range(struct.unpack_from('<H',raw,44)[0])]
            code_header=next(h for h in headers if h[0]==1 and h[6]&1)
            entry_bytes=raw[code_header[1]+values['_start']-code_header[2]:][:3]
            probes=[dict(address=values['_start'],bytes=list(entry_bytes)),
                    dict(address=values['signature'],bytes=[0x44,0x33,0x22,0x11]),dict(address=values['zero_word'],bytes=[0]*4)]
            case=dict(file=str(elf),descriptor=str(desc),valid=True,model=model,entry=values['_start'],probes=probes)
            cases.append(case);programs.append(dict(name=name,model=chip,cpuModel=model,descriptor=str(desc),
                entry=values['_start'],afterWaiti=values['after_waiti'],signature=values['signature'],zeroWord=values['zero_word'],
                hz=hz,case=case))
            artifacts[str(elf)]=sha(elf);artifacts[str(ld)]=sha(ld)
            if odd:continue
            def add(label,payload,expected,**fields):
                path=out/(name+'-'+label);path.write_bytes(payload)
                cases.append(dict(file=str(path),descriptor=str(desc),valid=False,error=expected,**fields))
                artifacts[str(path)]=sha(path)
            for label,offset,value,width,error in [
                ('machine.elf',18,40,2,'Xtensa executable'),('type.elf',16,3,2,'Xtensa executable'),
                ('entry.elf',24,values['signature'],4,'entry is outside executable loaded bytes'),
                ('entry-zero.elf',24,0,4,'entry is outside executable loaded bytes'),
                ('headers.elf',44,4097,2,'invalid program header table'),
                ('split-exec.elf',ph+12,code+0x1000,4,'identical LMA/VMA'),
                ('zero-fill-entry.elf',24,code_header[2]+code_header[4],4,'entry is outside executable loaded bytes'),
                ('flags.elf',ph+24,4,4,'entry is outside executable loaded bytes'),
                ('size.elf',ph+16,code_header[5]+1,4,'invalid load segment'),
                ('dynamic.elf',ph+32,2,4,'dynamic/interpreter/TLS')]:
                changed=bytearray(raw);struct.pack_into('<H' if width==2 else '<I',changed,offset,value);add(label,changed,error)
            add('raw.bin',bytes(32),'requires static ELF')
            add('truncated.elf',raw[:51],'Xtensa executable')
            changed=bytearray(raw);changed[5]=2;add('big-endian.elf',changed,'Xtensa executable')
            add('budget.elf',raw,'memory budget',memoryLimit=1024)
            add('raw-base.elf',raw,'not an ELF relocation',base=code)
        for label,fields in [('priority',dict(priority=4)),('irqs',dict(irqs=25)),('clock',dict(hz=240000001)),
                             ('architecture',dict(architecture='xtensa-lx7' if chip=='esp32' else 'xtensa-lx6')),
                             ('old-format',dict(version=2)),('alias',dict(alias=True))]:
            params=dict(model=model,architecture=architecture,code=code,data=data,hz=hz);params.update(fields)
            wrong=descriptor(chip+'-'+label,**params)
            cases.append(dict(file=str(out/(chip+'-even.elf')),descriptor=str(wrong),valid=False,
                error='writable aliases' if label=='alias' else 'unsupported Xtensa CPU descriptor'))
    project=out/'project';project.mkdir()
    sources=['engine/chips/src/chip.c','engine/chips/src/chip_cpu.c','engine/core/src/memory.c','engine/core/src/chip_memory.c']
    cmake='cmake_minimum_required(VERSION 3.20)\nproject(xtensa_loader C CXX)\nset(CMAKE_C_STANDARD 11)\nset(CMAKE_CXX_STANDARD 20)\n'
    cmake+='add_library(storage STATIC '+ ' '.join('"'+(ROOT/p).as_posix()+'"' for p in sources)+')\n'
    cmake+='target_include_directories(storage PUBLIC "'+(ROOT/'engine/chips/include').as_posix()+'" "'+(ROOT/'engine/core/include').as_posix()+'" "'+(ROOT/'engine/cpu/include').as_posix()+'")\n'
    cmake+='add_executable(loader "'+(ROOT/'core/src/mcu/lqemu/CheckedFirmwareLoader.cpp').as_posix()+'" "'+(ROOT/'core/test/core/mcu/CheckedFirmwareLoaderTest.cpp').as_posix()+'")\n'
    cmake+='target_include_directories(loader PRIVATE "'+(ROOT/'core/src').as_posix()+'" "'+(ROOT/'core/build/_deps/nlohmann_json-src/include').as_posix()+'")\ntarget_link_libraries(loader PRIVATE storage)\n'
    (project/'CMakeLists.txt').write_text(cmake)
    native=[];parity={}
    for compiler in ('gcc','msvc'):
        host=vc_environment() if compiler=='msvc' else dict(env);host['PATH']=prefix+host['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=host['PATH']);cxx=cc if compiler=='msvc' else shutil.which('g++',path=host['PATH'])
        inputs[str(Path(cc).resolve())]=sha(cc);inputs[str(Path(cxx).resolve())]=sha(cxx)
        build=out/('build-'+compiler);dump=out/('dump-'+compiler);dump.mkdir()
        local=json.loads(json.dumps(cases))
        for item in programs:
            case=next(c for c in local if c['file']==item['case']['file'] and c['valid'])
            case['dump']=str(dump/(item['name']+'.lqplan'))
        manifest=out/('cases-'+compiler+'.json');save(manifest,dict(descriptor=str(arm),cases=local))
        run(compiler+'-configure',['cmake','-S',project,'-B',build,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx],host)
        run(compiler+'-build',['cmake','--build',build,'-j','2'],host)
        output=run(compiler+'-loader',[build/'loader.exe',manifest],host)
        assert 'dll=not-loaded' in output
        for item in programs:
            plan=dump/(item['name']+'.lqplan');artifacts[str(plan)]=sha(plan)
            if compiler=='gcc':
                parity[item['name']]=sha(plan)
                native.append({k:v for k,v in item.items() if k!='case'}|dict(plan=str(plan),planSha256=sha(plan),descriptorSha256=sha(item['descriptor'])))
            else:assert parity[item['name']]==sha(plan),item['name']
    for group in (inputs,artifacts):
        for p,h in group.items():assert sha(p)==h,p
    report=dict(passed=True,scope='Core cold Xtensa direct ELF; no checked runtime/ROM boot',inputs=inputs,artifacts=artifacts,
        commands=commands,compilers=['gcc','msvc'],casesPerCompiler=len(cases),validPerCompiler=sum(c['valid'] for c in cases),
        refusedPerCompiler=sum(not c['valid'] for c in cases),nativeCases=native,planParity=parity)
    save(out/'report.json',report);print(json.dumps(dict(passed=True,cases=len(cases),nativePlans=len(native),output=str(out))))


if __name__=='__main__':main()
