"""Mutation controls for the disconnected AVR USB/PLL startup contract.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save, vc_environment


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'engine/cpu/avr/usb.c';header=ROOT/'engine/cpu/avr/usb.h';test=ROOT/'engine/tests/avr_usb_test.c'
    inputs={str(f):sha(f) for f in (source,header,test,Path(__file__).resolve())};commands=[];artifacts={};controls=[]
    variants=[('positive',None,None),
        ('lock-one-cycle-early','cycle>=s->lock_due','cycle+1>=s->lock_due'),
        ('writable-plock','}break;\n    }\n    case 0x52:', '}n.pllcsr=(uint8_t)((n.pllcsr&0xfe)|(value&1));break;\n    }\n    case 0x52:'),
        ('fake-endpoints','(a>=0xe0 && a<=0xe3)','(a>=0xe0 && a<=0xf3)'),
        ('wrong-id-status','case 0xd9:v=2;break;','case 0xd9:v=0;break;'),
        ('retain-device-mask','n.udien=0;','(void)n.udien;'),
        ('retrigger-pll','}else if(!(n.pllcsr&2)){','}else if(next&2){')]
    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else vc_environment()
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];env['VSLANG']='1033'
        cc=shutil.which('gcc' if compiler=='gcc' else 'cl',path=env['PATH']);assert cc;inputs[cc]=sha(cc)
        for name,old,new in variants:
            directory=out/(compiler+'-'+name);directory.mkdir();candidate=directory/'usb.c';body=source.read_text(encoding='utf-8')
            if old is not None:assert body.count(old)==1;body=body.replace(old,new)
            candidate.write_text(body,encoding='utf-8',newline='\n');exe=directory/'test.exe'
            args=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-I'+str(header.parent),candidate,test,'-o',exe] if compiler=='gcc' else [
                '/nologo','/std:c11','/O2','/W4','/WX','/D_CRT_SECURE_NO_WARNINGS','/I'+str(header.parent),candidate,test,'/Fo'+str(directory)+'\\','/Fe'+str(exe)]
            for phase,cmd,expected in (('compile',[cc,*args],0),('run',[exe],0 if old is None else 1)):
                cmd=list(map(str,cmd));r=subprocess.run(cmd,cwd=ROOT,env=env,capture_output=True,timeout=120)
                log=directory/(phase+'.log');log.write_bytes(r.stdout+r.stderr);artifacts[str(log)]=sha(log)
                commands.append(dict(name=compiler+'-'+name+'-'+phase,command=cmd,returncode=r.returncode,expected=expected,log=str(log)))
                assert r.returncode==expected,(name,compiler,phase,log)
            artifacts[str(candidate)]=sha(candidate);artifacts[str(exe)]=sha(exe)
            controls.append(dict(compiler=compiler,name=name,positive=old is None,detected=old is not None))
    for group in (inputs,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,controls=controls,
        positiveProcesses=2,negativeProcesses=12,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,positiveProcesses=2,negativeProcesses=12)))


if __name__=='__main__':main()
