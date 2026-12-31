"""Remove only Scheduler's handoff and require the real TCG input to refuse.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from build_current_irq_benchmark import tokens
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','clients','native','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();core=json.loads(a.core.read_text());clients=json.loads(a.clients.read_text());native=json.loads(a.native.read_text())
    assert core['passed'] and core['productionMain'] and clients['passed'] and native['passed'];out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    protected={str(f.resolve()):sha(f) for f in (a.core,a.clients,a.native,a.descriptor)}
    for report in (core,clients):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():assert sha(file)==digest,file;protected[file]=digest
    inputs={str(Path(__file__).resolve()):sha(__file__)};commands=[];artifacts={};env=vc_environment()
    def run(name,command,expected=0):
        log=out/(name+'.log');command=list(map(str,command))
        with log.open('wb') as stream:r=subprocess.run(command,env=env,cwd=out,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,log=str(log),sha256=sha(log)));artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==expected,(name,body[-2500:]);return body
    owner=ROOT/'core/src/simulation/Scheduler.cpp';body=owner.read_text(encoding='utf-8');old='if(m_beforeEvent)m_beforeEvent(m_nowNs,event.timer.get());';assert body.count(old)==1
    source=out/'Scheduler-no-handoff.cpp';source.write_bytes(body.replace(old,'/* negative: omit before-event recovery */').encode());artifacts[str(source)]=sha(source)
    build=Path(core['core']).parent;rows=json.loads((build/'compile_commands.json').read_text());row=next(row for row in rows if Path(row['file']).resolve()==owner.resolve())
    obj=out/'Scheduler-no-handoff.obj';command=tokens(row['command']);command[-1]=str(source)
    command=['/Fo'+str(obj) if value.startswith('/Fo') else '/Fd'+str(out/'negative.pdb') if value.startswith('/Fd') else value for value in command]
    command[1:1]=['/showIncludes','/I'+str(owner.parent)];text=run('compile-scheduler',command);artifacts[str(obj)]=sha(obj)
    for line in text.splitlines():
        m=re.match(r'Note: including file:\s+(.*)',line)
        if m:inputs[str(Path(m[1].strip()).resolve())]=sha(m[1].strip())
    command=next(row['command'].copy() for row in clients['commands'] if row['name']=='link-ingress')
    index=next(i for i,value in enumerate(command) if value.replace('\\','/').endswith('/simulation/Scheduler.cpp.obj'));command[index]=str(obj)
    exe=out/'negative-ingress.exe';command=['/out:'+str(exe) if v.lower().startswith('/out:') else '/pdb:'+str(out/'negative.pdb') if v.lower().startswith('/pdb:') else '/implib:'+str(out/'negative.lib') if v.lower().startswith('/implib:') else '/MAP:'+str(out/'negative.map') if v.startswith('/MAP:') else v for v in command]
    run('link-negative',command);artifacts[str(exe)]=sha(exe)
    env={key:value for key,value in env.items() if not key.startswith(('LQEMU','LASECSIMUL_'))}
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    text=run('negative',[exe,native['providers']['fast'],a.descriptor.resolve(),16000000,'dma','early','candidate',out/'negative.trace',out/'negative.json'],1)
    marker='!future.token && done==expected';assert marker in text,text[-2200:]
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,negativeDetected=True,marker=marker,
        recompiledProductionUnits=0,privateSchedulerUnitsRebuilt=1,nativeProviderRebuilt=False,automaticHandoffRequired=True,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,automaticHandoffControlDetected=True)))


if __name__=='__main__':main()
