"""Compile and reject IJMP/ICALL cost/address/stack/target-policy defects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'engine/cpu/avr/prototype.c';test=ROOT/'engine/tests/avr_indirect_flow_test.c'
    inputs={str(f):sha(f) for f in [source,test,ROOT/'engine/cpu/avr/prototype.h',Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py']}
    original=source.read_text(encoding='utf-8');commands=[];artifacts={};tools={}
    variants={
        'ijmp-one-cycle':('else if(op==0x9409)cost=2;','else if(op==0x9409)cost=1;'),
        'icall-four-cycles':('|| op==0x9509)cost=3;','|| op==0x9509)cost=4;'),
        'byte-target':('longtarget=s->r[30]|((unsigned)s->r[31]<<8);','longtarget=(s->r[30]|((unsigned)s->r[31]<<8))>>1;'),
        'return-pc-plus-two':('const unsigned value=call?next.pc:s->r[d];','const unsigned value=call?((next.pc+1)&0x3fff):s->r[d];'),
        'stack-low-byte':('if(call)s->sram[last-256]=(uint8_t)(value>>8);','if(call)s->sram[last-256]=(uint8_t)value;'),
        'target-policy-wrap':('if(longtarget>=16384)return -ERANGE; /* outside the finite checked profile */',
                              'if(longtarget>=16384)longtarget&=0x3fff; /* deliberately wrong checked-profile policy */'),
    }
    def run(name,cmd,env,expected=0):
        log=out/(name+'.log')
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert r.returncode==expected,name
    for compiler in ('gcc','msvc'):
        directory=out/compiler;directory.mkdir();env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        for label in ['positive',*variants]:
            variant=source
            if label!='positive':
                before,after=variants[label];assert original.count(before)==1,label
                variant=directory/(label+'.c');variant.write_text(original.replace(before,after),encoding='utf-8',newline='\n');artifacts[str(variant)]=sha(variant)
            exe=directory/(label+'.exe');include=str(ROOT/'engine/cpu/avr')
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+include,str(variant),str(test),'/Fe'+str(exe),'/Fo'+str(directory)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+include,str(variant),str(test),'-o',str(exe)]
            run(compiler+'-'+label+'-build',cmd,env);run(compiler+'-'+label,[str(exe)],env,0 if label=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for file,digest in {**inputs,**tools,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=2*len(variants)))
    print('AVR indirect flow controls passed: '+str(out))


if __name__=='__main__':main()
