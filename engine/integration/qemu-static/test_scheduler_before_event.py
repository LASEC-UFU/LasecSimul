"""Compile Scheduler handoff tests and a removed-hook negative control.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from prepare_provider_resources import dependencies
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);compiler=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe');assert compiler.is_file()
    env=dict(os.environ);env['PATH']=str(compiler.parent)+';'+env['PATH'];commands=[];artifacts={};inputs={str(file.resolve()):sha(file) for file in (compiler,Path(__file__))}
    def run(name,command,expected=0):
        log=out/(name+'.log');command=list(map(str,command))
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=150)
        commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,log=str(log),sha256=sha(log)));artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==expected,(name,body[-2000:]);return body
    flags=['-std=c++20','-O2','-pthread','-I'+str(ROOT/'core/src'),'-I'+str(ROOT/'core/include'),'-I'+str(ROOT/'core/src/simulation')]
    test=ROOT/'core/test/core/simulation/SchedulerBeforeEventTest.cpp';owner=ROOT/'core/src/simulation/Scheduler.cpp'
    files={}
    for name,source in [('test',test),('scheduler',owner)]:
        text=run('scan-'+name,[compiler,*flags,'-M',source])
        for file in dependencies(text.encode(),ROOT):inputs[str(file)]=sha(file)
        obj=out/(name+'.obj');run('compile-'+name,[compiler,*flags,'-c',source,'-o',obj]);artifacts[str(obj)]=sha(obj);files[name]=obj
    exe=out/'before-event.exe';run('link',[compiler,'-pthread',files['test'],files['scheduler'],'-o',exe]);artifacts[str(exe)]=sha(exe)
    positive=run('positive',[exe]);assert 'Before-event passed: scenarios=6 unlocked=1 fifo=1 componentOnly=1 failedRecoveryBlocksAction=1 hookDomainUnknown=1 handledPause=1 workerCleanup=1' in positive
    old='if(m_beforeEvent)m_beforeEvent(m_nowNs,event.timer.get());';body=owner.read_text(encoding='utf-8');assert body.count(old)==1
    source=out/'scheduler-without-hook.cpp';source.write_bytes(body.replace(old,'/* negative control: omit before-event recovery */').encode());artifacts[str(source)]=sha(source)
    obj=out/'negative.obj';run('compile-negative',[compiler,*flags,'-c',source,'-o',obj]);artifacts[str(obj)]=sha(obj)
    exe=out/'negative.exe';run('link-negative',[compiler,'-pthread',files['test'],obj,'-o',exe]);artifacts[str(exe)]=sha(exe)
    negative=run('negative',[exe],1);assert 'before-event (order==' in negative
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,scenarios=6,negativeControls=1,compilerJobs=1,throughputEvidence=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,scenarios=6,negativeControls=1)))


if __name__=='__main__':main()
