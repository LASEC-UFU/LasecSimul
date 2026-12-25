"""Compile and reject independent Timer4 synchronization/counter/TEMP/IRQ defects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from datetime import datetime,timezone
import time
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};tools={}
    source=ROOT/'engine/cpu/avr/timer4.c';test=ROOT/'engine/tests/avr_timer4_test.c';header=source.with_suffix('.h')
    inputs={str(f):sha(f) for f in (source,test,header,Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py')}
    text=source.read_text(encoding='utf-8');variants={'input-no-lag': ('w.at=t->half+3;', 'w.at=t->half+1;'), 'output-no-lag': ('at>3?at-3:0', 'at'), 'high-byte-lost': ('value=((unsigned)n.high<<8)|v;', 'value=v;'), 'counter-eight-bit': ('old==top?0:(old+1)&1023', 'old==top?0:(old+1)&255'), 'mask-ignored': ('t->visible.flags&t->mask&bits[i]', 't->visible.flags&bits[i]'), 'ack-first-only': ('bits[line-37]', 'bits[0]'), 'psr-zero-counter': ('if(slot==1 && (v&64))d->phase=0;', 'if(slot==1 && (v&64)){d->phase=0;d->counter=0;}'), 'lock-ignored': ('if(!(d->control[4]&128))memcpy', 'if(true)memcpy'), 'direction-not-reset': ('d->counter=(uint16_t)v;d->down=false;', 'd->counter=(uint16_t)v;'), 'compare-not-blocked': ('if(!d->block_compare)for', 'if(true)for')}
    def run(name,cmd,env,expected=0):
        log=out/(name+'.log');start=datetime.now(timezone.utc).isoformat();wall=time.perf_counter()
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log),startedUtc=start,elapsedSeconds=time.perf_counter()-wall))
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
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=20));print('AVR Timer4 controls passed: '+str(out))


if __name__=='__main__':main()
