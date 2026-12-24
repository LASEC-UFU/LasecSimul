"""Compile and reject deliberate CPSE/SBRC/SBRS defects on GCC/MSVC.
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
    source=ROOT/'engine/cpu/avr/prototype.c';test=ROOT/'engine/tests/avr_skip_test.c'
    inputs={str(f):sha(f) for f in [source,test,ROOT/'engine/cpu/avr/prototype.h',Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py']}
    text=source.read_text(encoding='utf-8');commands=[];artifacts={};tools={}
    branch='else if(register_skip(op))next.pc=(uint16_t)((s->pc+1+skipped_words(s,flash,op))&0x3fff);'
    variants={
        'one-cycle':('if(register_skip(op))cost=1+skipped_words(s,flash,op);','if(register_skip(op))cost=1;'),
        'compare-reversed':('s->r[d]==s->r[r]','s->r[d]!=s->r[r]'),
        'bit-reversed':('==((op&0x0200)!=0)','!=((op&0x0200)!=0)'),
        'long-as-short':('0x9200)?2:1;','0x9200)?1:1;'),
        'skipped-retired':(branch,branch.replace('next.pc=','next.instructions+=skipped_words(s,flash,op);next.pc=').replace('else if(register_skip(op))','else if(register_skip(op)){')+'}'),
        'flags-lost':(branch,branch.replace('else if(register_skip(op))','else if(register_skip(op)){')+'next.sreg=0;}'),
    }
    def run(label,cmd,env,expected=0):
        log=out/(label+'.log')
        with log.open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=label,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert r.returncode==expected,label
    for compiler in ('gcc','msvc'):
        d=out/compiler;d.mkdir();env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        for label in ['positive',*variants]:
            variant=source
            if label!='positive':
                anchor,replacement=variants[label];assert text.count(anchor)==1,label
                variant=d/(label+'.c');variant.write_text(text.replace(anchor,replacement),encoding='utf-8',newline='\n');artifacts[str(variant)]=sha(variant)
            exe=d/(label+'.exe');inc=str(ROOT/'engine/cpu/avr')
            cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2','/I'+inc,str(variant),str(test),'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+inc,str(variant),str(test),'-o',str(exe)]
            run(compiler+'-'+label+'-build',cmd,env);run(compiler+'-'+label,[str(exe)],env,0 if label=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for path,digest in {**inputs,**tools,**artifacts}.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=2*len(variants)))
    print('AVR skip controls passed: '+str(out))


if __name__=='__main__':main()
