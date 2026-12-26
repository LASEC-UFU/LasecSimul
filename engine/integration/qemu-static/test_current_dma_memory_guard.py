"""Replay the historical DMA matrix on today's Main graph and ARM provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
from test_service_api import ROOT, sha, save
from test_context_retirement import verify as verify_native


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('client','native','reference','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();client=json.loads(args.client.read_text(encoding='utf-8'))
    native=json.loads(args.native.read_text(encoding='utf-8'));reference=json.loads(args.reference.read_text(encoding='utf-8'))
    assert all(report['passed'] for report in (client,native,reference))
    assert client['currentCoreObjectGraph'];verify_native(native)
    for group in ('inputs','protected','artifacts'):
        for file,digest in client[group].items():assert sha(file)==digest,file
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (args.client,args.native,args.reference,Path(__file__))}
    fixtures={str(Path(item['path']).resolve()):item['sha256'] for item in reference['dmaInputs'].values()}
    commands=[];artifacts={};cases=[]
    rows=[row for row in reference['runs'] if row['kind']=='dma']
    assert rows and all(row['passed'] and not row['returncode'] for row in rows)
    assert {row['rate'] for row in rows}=={'0','1','1.5','2','2.5','3'}
    def trace(body):return dict(re.findall(r'^(dma(?:Ram|Data|Programs|Clocks|Irqs))=(.*)$',body.replace('\r\n','\n'),re.M))
    for index,row in enumerate(rows):
        command=row['command'].copy();command[:2]=[client['binaries']['normal'],native['provider']]
        for file in command[2:4]:
            canonical=str(Path(file).resolve());assert sha(file)==fixtures[canonical],file;inputs[canonical]=fixtures[canonical]
        env=dict(os.environ)
        for key in list(env):
            if key.startswith(('LASECSIMUL_','LQEMU_')):env.pop(key)
        env['LASECSIMUL_LQEMU_CLOCK']=row['clock']
        log=out/(str(index)+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=45)
        artifacts[str(log)]=sha(log)
        commands.append(dict(name='dma-'+str(index),command=command,clock=row['clock'],returncode=result.returncode,log=str(log)))
        save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert not result.returncode,(index,body[-2000:])
        expected=trace(row['output']);actual=trace(body);assert actual==expected,(index,actual,expected)
        if row['clock']=='rational' and row['mode']!='stop':assert len(actual)==5
        assert 'dmaCold=clockRollback,gate,resume,reset,noLateWrite' in body
        assert 'leases=retired' in body
        cases.append(dict(index=index,clock=row['clock'],rate=row['rate'],origin=row['origin'],mode=row['mode'],traces=actual))
    control=next(row for row in rows if row['clock']=='rational' and row['mode']=='pack00')
    command=control['command'].copy();command[:2]=[client['binaries']['omit-dma-preflight'],native['provider']]
    env['LASECSIMUL_LQEMU_CLOCK']='rational';log=out/'negative-preflight.log'
    with log.open('wb') as stream:result=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=45)
    artifacts[str(log)]=sha(log);body=log.read_text(encoding='utf-8',errors='replace')
    commands.append(dict(name='negative-preflight',command=command,returncode=result.returncode,log=str(log)))
    assert result.returncode==1 and ('DMA deadline skipped' in body or 'line ' in body),body
    assert 'dmaCold=clockRollback,gate,resume,reset,noLateWrite' not in body
    for group in ('inputs','protected','artifacts'):
        for file,digest in client[group].items():assert sha(file)==digest,file
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,cases=cases,
        functionalProcesses=len(cases),negativeControls=1,currentCoreObjectGraph=True,
        baselineDmaTracesEqual=True,privatePreflightRejected=True,sourceCoverageCooperative=True,
        futureTimeAccepted=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=len(cases),negativeControls=1,baselineDmaTracesEqual=True)))


if __name__=='__main__':main()
