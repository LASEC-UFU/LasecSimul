"""Reject ATmega32U4 ADC channel, reference, IRQ, lock and DIDR defects.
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
    source=ROOT/'engine/cpu/avr/adc.c';test=ROOT/'engine/tests/avr_adc32u4_test.c';header=ROOT/'engine/cpu/avr/adc.h'
    inputs={str(f):sha(f) for f in (source,test,header,Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py')}
    text=source.read_text(encoding='utf-8');variants={
        'request-mux5-lost':('n.selected=n.mux;n.selected_b=n.control_b;','n.selected=n.mux;n.selected_b=0;'),
        'start-mux5-lost':('s->selected_b=s->control_b;','s->selected_b=0;'),
        'sample-mux5-live':('(s->selected&31)|(s->selected_b&32)','(s->selected&31)|(s->control_b&32)'),
        'reference-wrong':('s->leonardo?2560000:1100000','s->leonardo?1100000:1100000'),
        'scale-wrong':('s->leonardo?1023u:1024u','s->leonardo?1024u:1024u'),
        'irq-uno':('(s->leonardo?28:20)','(s->leonardo?20:20)'),
        'irq-vector-instead-of-line':('(s->leonardo?28:20)','(s->leonardo?29:20)'),
        'didr0-uno':('n.leonardo?0xf3:0x3f','n.leonardo?0x3f:0x3f'),
        'didr2-lost':('n.didr2=v&0x3f;','n.didr2=0;'),
        'mask-ignored':('(s->control&24)==24','(s->control&16)==16'),
        'w1c-ignored':('uint8_t flag=(uint8_t)((old&16)&~v);','uint8_t flag=(uint8_t)(old&16);'),
        'overwrite-locked':('if(!n.locked)n.result=n.held;','n.result=n.held;'),
        'first-duration':('s->first_active?25u:13u','s->first_active?13u:13u'),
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
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=26));print('AVR ADC32U4 controls passed: '+str(out))


if __name__=='__main__':main()
