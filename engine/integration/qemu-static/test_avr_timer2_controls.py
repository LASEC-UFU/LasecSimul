"""Reject Timer2 divisor, phase, prescaler, IRQ and asynchronous-mode defects.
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
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};tools={}
    source=ROOT/'engine/cpu/avr/timer2.c';test=ROOT/'engine/tests/avr_timer2_test.c';header=ROOT/'engine/cpu/avr/timer2.h'
    inputs={str(f):sha(f) for f in (source,test,header,Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py')}
    text=source.read_text();variants={
        'divisor32':('0,1,8,32,64,128,256,1024','0,1,8,64,64,128,256,1024'),
        'divisor128':('0,1,8,32,64,128,256,1024','0,1,8,32,64,256,256,1024'),
        'prescaler-reset':('if(v&2)n.phase=0;','/* omit PSRASY reset */'),
        'phase-top':('if(t->counter==255){t->down=true;','if(t->counter==254){t->down=true;'),
        'fast-top-suppression':('m==7?old==t->active[0]','m==7?a'),
        'irq-vector':('const unsigned lines[]={8,6,7};','const unsigned lines[]={8,7,6};'),
        'async-accepted':('if(v&0x60)return -ENOTSUP;','(void)v;'),
        'deadline-phase':('(uint64_t)i*div-t->phase%div','(uint64_t)i*div'),
    }
    def run(name,cmd,env,expected=0):
        log=out/(name+'.log')
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert r.returncode==expected,(name,log.read_text(errors='replace')[-3000:])
    for compiler in ('gcc','msvc'):
        d=out/compiler;d.mkdir();env=vc_environment() if compiler=='msvc' else dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        for label in ('positive',*variants):
            variant=source
            if label!='positive':
                before,after=variants[label];assert text.count(before)==1,label;variant=d/(label+'.c');variant.write_text(text.replace(before,after),encoding='utf-8',newline='\n');artifacts[str(variant)]=sha(variant)
            exe=d/(label+'.exe');inc=str(header.parent)
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+inc,str(variant),str(test),'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+inc,str(variant),str(test),'-o',str(exe)]
            run(compiler+'-'+label+'-build',cmd,env);run(compiler+'-'+label,[str(exe)],env,0 if label=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for group in (inputs,tools,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=16));print('AVR Timer2 controls passed: '+str(out))


if __name__=='__main__':main()
