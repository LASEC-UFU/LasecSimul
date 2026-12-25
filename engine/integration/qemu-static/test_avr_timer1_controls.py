"""Compile and reject Timer1 register/counter/deadline/IRQ defects.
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
    source=ROOT/'engine/cpu/avr/timer1.c';test=ROOT/'engine/tests/avr_timer1_test.c';other=ROOT/'engine/cpu/avr/timer0.c'
    inputs={str(f):sha(f) for f in [source,test,other,ROOT/'engine/cpu/avr/timer1.h',ROOT/'engine/cpu/avr/timer0.h',Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py']}
    text=source.read_text(encoding='utf-8');commands=[];artifacts={};tools={}
    variants={
        'timer3-irq-map':('const uint8_t irqs[]={34,31,32,33,30};','const uint8_t irqs[]={19,16,17,18,15};'),
        'timer3-address-alias':('return UINT16_MAX;','return a;'),
        'timer3-mask-address':('if(a==0x71)return 0x6f;','if(a==0x71)return 0x36;'),
        'high-write-immediate':('else if(a&1)n.temp=value;','else if(a&1){*word(&n,a)=(uint16_t)((unsigned)value<<8);n.temp=value;}'),
        'ocr-read-temp':('else value=(uint8_t)(a&1?v>>8:v);','else value=(uint8_t)(a&1?n.temp:v);'),
        'bottom-overflow-late':('if(n>=p-pos)t->flags|=1;','if(n>p-pos)t->flags|=1;'),
        'pwm-buffer-immediate':('if(!pwm(mode(&n)))memcpy(n.active,n.ocr,sizeof(n.active));','if(!pwm(mode(&n)) || a==0x8a)memcpy(n.active,n.ocr,sizeof(n.active));'),
        'capture-irq-mask':('const unsigned masks[]={1,2,4,8,32};uint64_t result=0;','const unsigned masks[]={1,2,4,8,16};uint64_t result=0;'),
        'prescaler-no-reset':('if(value&1)n.phase=0;','/* mutation: omit synchronous prescaler reset */'),
        'deadline-no-phase':('elapsed*div-t->phase%div','elapsed*div'),
        'compare-not-blocked':('const bool blocked=t->block_compare;','const bool blocked=false;'),
    }
    def run(name,cmd,env,expected=0):
        log=out/(name+'.log')
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands);assert r.returncode==expected,name
    for compiler in ('gcc','msvc'):
        d=out/compiler;d.mkdir();env=vc_environment() if compiler=='msvc' else dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        for label in ['positive',*variants]:
            variant=source
            if label!='positive':
                before,after=variants[label];assert text.count(before)==1,label;variant=d/(label+'.c');variant.write_text(text.replace(before,after),encoding='utf-8',newline='\n');artifacts[str(variant)]=sha(variant)
            exe=d/(label+'.exe');inc=str(ROOT/'engine/cpu/avr')
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+inc,str(variant),str(other),str(test),'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+inc,str(variant),str(other),str(test),'-o',str(exe)]
            run(compiler+'-'+label+'-build',cmd,env);run(compiler+'-'+label,[str(exe)],env,0 if label=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for file,digest in {**inputs,**tools,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=2*len(variants)))
    print('AVR Timer1 controls passed: '+str(out))


if __name__=='__main__':main()
