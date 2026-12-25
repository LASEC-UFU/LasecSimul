"""Compile and reject independent AVR unary arithmetic/shift defects.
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
    source=ROOT/'engine/cpu/avr/prototype.c';test=ROOT/'engine/tests/avr_unary_test.c';header=source.with_suffix('.h')
    inputs={str(f):sha(f) for f in (source,test,header,Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py')}
    text=source.read_text(encoding='utf-8');variants={'neg-value': ('(uint8_t)(0u-a)', '(uint8_t)(1u-a)'), 'neg-half': ('(((a|value)&8)?32:0)', '0'), 'inc-overflow': ('v=shape==0x9403?a==127:a==128', 'v=a==128'), 'dec-value': ('shape==0x9403?a+1:a-1', 'shape==0x9403?a+1:a-2'), 'incdec-carry': ('(s->sreg&0xe1)|((n!=v)?16:0)', '(s->sreg&0xe0)|((n!=v)?16:0)'), 'asr-zero-fill': ('shape==0x9405?(a&128)', 'shape==0x9405?0'), 'shift-carry': ('c=(a&1)!=0', 'c=false'), 'ror-carry-in': ('((s->sreg&1)<<7)', '0'), 'shift-zero': ('(s->sreg&0xe0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|(!value?2:0)|(c?1:0));\n    }else if(status_bit)', '(s->sreg&0xe0)|((n!=v)?16:0)|(v?8:0)|(n?4:0)|((!value && (s->sreg&2))?2:0)|(c?1:0));\n    }else if(status_bit)'), 'cost-two': ('else if(word_math)cost=2;', 'else if(unary_bits)cost=2;\n    else if(word_math)cost=2;')}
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
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=20));print('AVR unary controls passed: '+str(out))


if __name__=='__main__':main()
