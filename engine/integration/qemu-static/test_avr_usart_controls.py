"""Compile and reject independent AVR USART buffer/wire/IRQ defects.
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
    source=ROOT/'engine/cpu/avr/usart.c';test=ROOT/'engine/tests/avr_usart_test.c';header=source.with_suffix('.h')
    inputs={str(f):sha(f) for f in (source,test,header,Path(__file__).resolve(),ROOT/'engine/integration/qemu-static/test_service_api.py')}
    text=source.read_text(encoding='utf-8');variants={
        'tx-inverted':('s->tx_frame=(uint16_t)(data<<1);','s->tx_frame=(uint16_t)((data<<1)|1);'),
        'parity-inverted':('return p!=0;','return p==0;'),
        'one-sample-vote':('s->rx_ones>=2','s->rx_ones>=1'),
        'overwrite-holding':('}else if(!n.tx_full){','}else if(true){'),
        'disable-immediate':('else if(!n.tx_active && !n.tx_full)n.tx_enabled=false;','else n.tx_enabled=false;'),
        'txc-not-cleared':('(n.a&64&~v)|(v&2)','(n.a&64)|(v&2)'),
        'udre-mask-ignored':('(s->b&32) && !s->tx_full','!s->tx_full'),
        'ack-rx-clears':('if(line==first+2)n.a&=0xbf;','if(line==first)n.rx_count=0;if(line==first+2)n.a&=0xbf;'),
        'fifo-errors-lost':('s->rx_errors[s->rx_count++]=s->pending_error;','s->rx_errors[s->rx_count++]=0;'),
        'dor-lost':('s->rx_pending_full=false;s->rx_error=8;','s->rx_pending_full=false;s->rx_error=0;'),
    }
    u4variants={
        'wrong-bank-alias':('if(s->model){if(a<0xc8 || a>0xce)return UINT16_MAX;a-=8;}','if(s->model && a>=0xc8 && a<=0xce)a-=8;'),
        'irq-reset-offset':('unsigned first=s->model?24:17;\n','unsigned first=s->model?25:17;\n'),
        'ack-reset-offset':('unsigned first=s->model?24:17;if(line','unsigned first=s->model?25:17;if(line'),
        'flow-control-silently-accepted':('if(a==0xc3 && v)return -ENOTSUP;','if(a==0xc3 && v>3)return -ENOTSUP;'),
        'flow-reset-enqueues-byte':('}else if(a==0xc3){ /* UCSR1D flow control disabled; no other state. */\n    }else if(!n.tx_full){','}else if(!n.tx_full){'),
        'flow-read-nonzero':('case 0xc2:v=n.c;break;','case 0xc3:v=3;break;case 0xc2:v=n.c;break;'),
    }
    def run(name,cmd,env,expected=0):
        log=out/(name+'.log');start=datetime.now(timezone.utc).isoformat();wall=time.perf_counter()
        with log.open('wb') as file:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=file,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log),startedUtc=start,elapsedSeconds=time.perf_counter()-wall))
        save(out/'commands.json',commands);assert r.returncode==expected,(name,log.read_text(errors='replace')[-3000:])
    for compiler in ('gcc','msvc'):
        env=vc_environment() if compiler=='msvc' else dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        cc=shutil.which('cl' if compiler=='msvc' else 'gcc',path=env['PATH']);assert cc;tools[cc]=sha(cc)
        for model in ('atmega328p','atmega32u4'):
            d=out/compiler/model;d.mkdir(parents=True)
            selected=dict(variants)
            if model=='atmega32u4':selected.update(u4variants)
            for label in ('positive',*selected):
                variant=source
                if label!='positive':
                    before,after=selected[label];assert text.count(before)==1,label;variant=d/(label+'.c');variant.write_text(text.replace(before,after),encoding='utf-8',newline='\n');artifacts[str(variant)]=sha(variant)
                exe=d/(label+'.exe');inc=str(header.parent)
                defines=(['/DLQ_AVR_USART1_TEST=1'] if compiler=='msvc' else ['-DLQ_AVR_USART1_TEST=1']) if model=='atmega32u4' else []
                cmd=[cc,'/nologo','/std:c11','/W4','/WX','/O2',*defines,'/I'+inc,str(variant),str(test),'/Fe'+str(exe),'/Fo'+str(d)+'/'] if compiler=='msvc' else [cc,'-std=c11','-Wall','-Wextra','-Werror','-O2',*defines,'-I'+inc,str(variant),str(test),'-o',str(exe)]
                run(compiler+'-'+model+'-'+label+'-build',cmd,env);run(compiler+'-'+model+'-'+label,[str(exe)],env,0 if label=='positive' else 1);artifacts[str(exe)]=sha(exe)
    for group in (inputs,tools,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,tools=tools,artifacts=artifacts,commands=commands,controls=52));print('AVR USART controls passed: '+str(out))


if __name__=='__main__':main()
