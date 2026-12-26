"""Negative controls for AVR signed/fractional multiply timing and flags.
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
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);source=ROOT/'engine/cpu/avr/prototype.c';test=ROOT/'engine/tests/avr_multiply_test.c';header=source.with_suffix('.h')
    inputs={str(f):sha(f) for f in (source,test,header,Path(__file__).resolve())};commands=[];artifacts={};controls=[]
    variants=[('positive',None,None),('one-cycle','else if(word_math || multiply(op))cost=2;','else if(word_math || multiply(op))cost=1;'),
        ('unsigned-left','const int a=signed_d && s->r[d]>=128?(int)s->r[d]-256:s->r[d];','const int a=signed_d?s->r[d]:s->r[d];'),
        ('shifted-carry','((raw>>15)&1)','((value>>15)&1)'),('missing-shift','(uint16_t)((unsigned)raw*2u)','raw'),
        ('lost-sreg','(s->sreg&0xfc)|(value==0?2:0)','(s->sreg&0)|(value==0?2:0)')]
    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else vc_environment();env['VSLANG']='1033';env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        cc=shutil.which('gcc' if compiler=='gcc' else 'cl',path=env['PATH']);assert cc;inputs[cc]=sha(cc)
        for name,old,new in variants:
            directory=out/(compiler+'-'+name);directory.mkdir();file=directory/'prototype.c';body=source.read_text(encoding='utf-8')
            if old is not None:assert body.count(old)==1;body=body.replace(old,new)
            file.write_text(body,encoding='utf-8',newline='\n');exe=directory/'test.exe'
            flags=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-I'+str(header.parent),file,test,'-o',exe] if compiler=='gcc' else [
                '/nologo','/std:c11','/O2','/W4','/WX','/D_CRT_SECURE_NO_WARNINGS','/I'+str(header.parent),file,test,'/Fo'+str(directory)+'\\','/Fe'+str(exe)]
            for phase,cmd,expected in [('build',[cc,*flags],0),('run',[exe],0 if old is None else 1)]:
                cmd=list(map(str,cmd));log=directory/(phase+'.log')
                with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
                artifacts[str(log)]=sha(log);commands.append(dict(name=compiler+'-'+name+'-'+phase,command=cmd,returncode=r.returncode,expected=expected,log=str(log),logSha256=sha(log)));save(out/'commands.json',commands)
                assert r.returncode==expected,log
            artifacts[str(file)]=sha(file);artifacts[str(exe)]=sha(exe);controls.append(dict(compiler=compiler,name=name,positive=old is None))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,controls=controls,positiveProcesses=2,negativeProcesses=10,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,positiveProcesses=2,negativeProcesses=10)))


if __name__=='__main__':main()
