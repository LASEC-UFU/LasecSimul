"""Assemble owned M4F stress payloads and pin their generated C++ fixture.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
from test_service_api import ROOT,sha,save


def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--output',type=Path,required=True);args=parser.parse_args()
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);tools=Path('C:/SourceCode/tools/msys64/ucrt64/bin')
    source=ROOT/'engine/tests/fixtures/compact_frame_payload.S';env=dict(os.environ);env['PATH']=str(tools)+';'+env['PATH']
    obj=out/'payload.o';elf=out/'payload.elf';binary=out/'payload.bin';commands=[]
    def run(name,cmd):
        cmd=list(map(str,cmd));log=out/(name+'.log');result=subprocess.run(cmd,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=40)
        log.write_bytes(result.stdout);commands.append(dict(name=name,command=cmd,returncode=result.returncode,log=str(log),sha256=sha(log)))
        assert not result.returncode,log;return result.stdout.decode()
    run('assemble',[tools/'arm-none-eabi-as.exe','-mcpu=cortex-m4','-mfpu=fpv4-sp-d16','-mthumb','-o',obj,source])
    run('link',[tools/'arm-none-eabi-ld.exe','-Ttext=0','-e','compact_fpu','-o',elf,obj])
    run('binary',[tools/'arm-none-eabi-objcopy.exe','-O','binary','-j','.text',elf,binary])
    symbols=run('symbols',[tools/'arm-none-eabi-nm.exe','-n',elf]);relocations=run('relocations',[tools/'arm-none-eabi-objdump.exe','-r',elf])
    assert 'R_ARM_' not in relocations
    labels={name:int(value,16)&~1 for value,name in re.findall(r'^([0-9a-f]+)\s+[Tt]\s+(compact_\w+)$',symbols.replace('\r\n','\n'),re.M)}
    assert set(labels)=={'compact_fpu','compact_fpu_loop','compact_system','compact_fault'}
    raw=binary.read_bytes();header=ROOT/'engine/tests/fixtures/compact_frame_payload.hpp'
    text='// Generated from compact_frame_payload.S; see the assembly receipt.\n// SPDX-License-Identifier: GPL-3.0-or-later\n#pragma once\n#include <cstdint>\n'
    text+='inline constexpr uint8_t compactFramePayload[]={'+','.join(hex(v) for v in raw)+'};\n'
    for name,value in sorted(labels.items()):text+='inline constexpr unsigned '+name+'='+str(value)+';\n'
    header.write_bytes(text.encode());inputs={str(file):sha(file) for file in (source,Path(__file__).resolve(),*[tools/name for name in ('arm-none-eabi-as.exe','arm-none-eabi-ld.exe','arm-none-eabi-objcopy.exe','arm-none-eabi-nm.exe','arm-none-eabi-objdump.exe')])}
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,labels=labels,artifacts={str(file):sha(file) for file in (obj,elf,binary,header)},bytes=len(raw)))
    print(json.dumps(dict(passed=True,bytes=len(raw),labels=labels,headerSha256=sha(header))))


if __name__=='__main__':main()
