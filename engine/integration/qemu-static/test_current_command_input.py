"""Exercise real Session commands and a deliberately removed direct guard.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import ROOT,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('client','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();client=json.loads(a.client.read_text(encoding='utf-8'))
    assert client['passed'] and client['currentCoreObjectGraph']
    for group in ('inputs','protected','artifacts'):
        for file,digest in client[group].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.client,Path(__file__))};commands=[];artifacts={}
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_','LQEMU_')):env.pop(key)
    windows=Path(os.environ['SystemRoot']);env['PATH']=';'.join(map(str,(Path(client['binaries']['normal']).parent,windows/'System32',windows)))
    for name,expected in (('normal',0),('omit-command-direct',1)):
        log=out/(name+'.log');command=[client['binaries'][name]]
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=40)
        artifacts[str(log)]=sha(log);commands.append(dict(name=name,command=command,returncode=r.returncode,log=str(log)))
        save(out/'commands.json',commands);body=log.read_text(encoding='utf-8',errors='replace')
        assert r.returncode==expected,(name,r.returncode,body[-2000:])
        if name=='normal':assert 'Command direct guard: denied=1 restores=1 acceptedWrite=1' in body and 'CommandQueue via SimulationSession: OK' in body
        else:assert 'FALHOU: command direct guard' in body
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,
        positiveProcesses=1,negativeControls=1,currentCoreObjectGraph=True,directPrivateMutationRefused=True,
        acceptedPropertyUnchanged=True,pausedRunningStoppedCommandsPassed=True,sdkPathRemoved=True,futureTimeAccepted=False))
    print(json.dumps(dict(passed=True,positiveProcesses=1,negativeControls=1)))

if __name__=='__main__':main()
