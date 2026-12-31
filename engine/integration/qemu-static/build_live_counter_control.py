"""Corrupt only the live receipt counter; reuse verified client objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
from test_service_api import sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('candidate','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();ref=json.loads(a.candidate.read_text());assert ref['passed'] and ref['liveAggregateCounter'] and not ref['liveCounterCorrupt']
    protected={str(a.candidate.resolve()):sha(a.candidate)}
    for group in ('inputs','protected','artifacts'):
        for file,digest in ref[group].items():assert sha(file)==digest,file;protected[file]=digest
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(Path(__file__).resolve()):sha(__file__)};artifacts={};commands=[];env=vc_environment()
    def run(name,command):
        log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,env=env,cwd=out,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=command,returncode=result.returncode,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert not result.returncode,(name,body[-2000:]);return body
    for file in a.candidate.parent.iterdir():
        if file.suffix in ('.hpp','.h','.inc'):
            target=out/file.name;shutil.copy2(file,target);artifacts[str(target)]=sha(target)
    previous=a.candidate.parent/'live-session.cpp';text=previous.read_text();old='out=receipt.end_cycles;return 0;';assert text.count(old)==1
    source=out/previous.name;source.write_bytes(text.replace(old,'out=receipt.end_cycles+1;return 0;').encode());artifacts[str(source)]=sha(source)
    obj=out/'live-session.obj';row=next(row for row in ref['commands'] if row['name']=='compile-live-session')
    command=['/Fo'+str(obj) if value.startswith('/Fo') else '/Fd'+str(out/'live-session.pdb') if value.startswith('/Fd') else value for value in row['command']];command[-1]=str(source)
    body=run('compile-live-session',command)
    for line in body.splitlines():
        m=re.match(r'Note: including file:\s+(.*)',line)
        if m:inputs[str(Path(m[1].strip()).resolve())]=sha(m[1].strip())
    artifacts[str(obj)]=sha(obj)
    row=next(row for row in ref['commands'] if row['name']=='link-benchmark');command=row['command'].copy()
    oldobj=str(Path(ref['binaries']['benchmark']).parent/'live-session.obj');assert command.count(oldobj)==1;command[command.index(oldobj)]=str(obj)
    exe=out/'counter-control.exe'
    command=['/out:'+str(exe) if value.lower().startswith('/out:') else '/pdb:'+str(out/'counter-control.pdb') if value.lower().startswith('/pdb:') else '/implib:'+str(out/'counter-control.lib') if value.lower().startswith('/implib:') else '/MAP:'+str(out/'counter-control.map') if value.startswith('/MAP:') else value for value in command]
    run('link-counter-control',command);artifacts[str(exe)]=sha(exe)
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,binary=str(exe),rebuiltClientUnits=1,reusedClientUnits=4,negativeOnly=True,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,rebuiltClientUnits=1,reusedClientUnits=4)))


if __name__=='__main__':main()
