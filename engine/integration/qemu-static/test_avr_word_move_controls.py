"""Compile and reject defects in MOV/MOVW/ADIW/SBIW semantics.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save, vc_environment

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'engine/cpu/avr/prototype.c';test=ROOT/'engine/tests/avr_word_move_test.c'
    inputs={str(f):sha(f) for f in [source,test,ROOT/'engine/cpu/avr/prototype.h',Path(__file__).resolve()]}
    text=source.read_text(encoding='utf-8');commands=[];artifacts={};tools={}
    variants={
        'word-one-cycle':('else if(word_math)cost=2;','else if(word_math)cost=1;'),
        'word-no-carry':('c=sub?!old_n&&n:old_n&&!n;','c=false;'),
        'move-flags':('else if(family==0x2c00)next.r[d]=s->r[r];','else if(family==0x2c00){next.r[d]=s->r[r];next.sreg=0;}'),
        'move-word-high':('next.r[dest+1]=s->r[source+1];','next.r[dest+1]=s->r[source];'),
    }
    def run(label,cmd,env,expected=0):
        with (out/(label+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=label,command=cmd,returncode=r.returncode,expected=expected));save(out/'commands.json',commands);assert r.returncode==expected,label
    for compiler in ('gcc','msvc'):
        d=out/compiler;d.mkdir();env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        for label in ['positive',*variants]:
            variant=source
            if label!='positive':
                anchor,replacement=variants[label];assert text.count(anchor)==1,label
                variant=d/(label+'.c');variant.write_text(text.replace(anchor,replacement),encoding='utf-8',newline='\n')
            exe=d/(label+'.exe');inc=str(ROOT/'engine/cpu/avr')
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+inc,str(variant),str(test),'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+inc,str(variant),str(test),'-o',str(exe)]
            run(compiler+'-'+label+'-build',cmd,env);run(compiler+'-'+label,[str(exe)],env,0 if label=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for path,digest in {**inputs,**tools,**artifacts}.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=8))
    print('AVR word/move controls passed: '+str(out))
if __name__=='__main__':main()
