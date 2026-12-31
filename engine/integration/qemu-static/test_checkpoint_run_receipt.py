"""Compare aggregate receipt against separate calls, fault recovery and cost.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
from provider_resource_info import inspect
from test_context_retirement import verify
from test_service_api import sha,save


def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--functional-only',action='store_true');p.add_argument('--verify-existing',action='store_true',help='Verify saved commands/logs/states without repeating measured windows')
    a=p.parse_args();root=a.experiment.resolve();clients=read(root/'clients-v3/report.json')
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    builds={};inputs={str(file.resolve()):sha(file) for file in (a.descriptor,Path(__file__),root/'clients-v3/report.json')}
    for key,name in [('fast','native-v2'),('corrupt','native-corrupt-v2'),('run-error','native-run-failure-v1'),('sample-error','native-sample-failure-v1')]:
        report=read(root/name/'report.json');assert report['passed'];native=read(report['nativeReport']);verify(native)
        for group in ('inputs','artifacts','closures'):
            for file,digest in report[group].items():assert sha(file)==digest,file
        builds[key]=report;inputs[str(root/name/'report.json')]=sha(root/name/'report.json')
    out=a.output.resolve()
    if not a.verify_existing:out.mkdir(parents=True,exist_ok=False)
    observed=read(out/'commands.json') if a.verify_existing else []
    commands=[];artifacts={};functional=[];pairs=[];negative=[]
    env={key:value for key,value in os.environ.items() if not key.startswith(('LQEMU','LASECSIMUL_'))};env['LASECSIMUL_LQEMU_CLOCK']='rational'
    def run(name,provider,hz,mode,variant,blocks,expected=0):
        state=out/(name+'.json');ram=out/(name+'.ram');log=out/(name+'.log')
        cmd=list(map(str,[clients['binaries']['aggregate'],builds[provider]['provider'],a.descriptor.resolve(),hz,mode,variant,blocks,state,ram]))
        if a.verify_existing:
            row=observed[len(commands)];assert row['name']==name and row['command']==cmd and row['expected']==expected and sha(log)==row['sha256']
            code=row['returncode']
        else:
            with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
            code=r.returncode
        commands.append(dict(name=name,command=cmd,returncode=code,expected=expected,log=str(log),sha256=sha(log)));artifacts[str(log)]=sha(log)
        if not a.verify_existing:save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert code==expected,(name,body[-2200:])
        if expected:return body
        assert 'closed=1 affinityRestored=1' in body and 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
        for file in (state,ram):artifacts[str(file)]=sha(file)
        data=read(state);assert data['blocks']==blocks
        return dict(state=data,ramSha256=sha(ram),stateFile=str(state),ramFile=str(ram))
    def same(left,right):
        assert {k:v for k,v in left['state'].items() if k!='wallNs'}=={k:v for k,v in right['state'].items() if k!='wallNs'}
        assert Path(left['ramFile']).read_bytes()==Path(right['ramFile']).read_bytes()
    for hz in (12000000,16000000,168000000):
        for mode in ('commit','abort','prefix','mmio'):
            rows={variant:run('functional-'+str(hz)+'-'+mode+'-'+variant,'fast',hz,mode,variant,32) for variant in ('separate','aggregate')}
            same(rows['separate'],rows['aggregate']);functional.append(dict(hz=hz,mode=mode,**rows))
        for mode in ('run-error','sample-error'):
            row=run('functional-'+str(hz)+'-'+mode,mode,hz,mode,'aggregate',32);assert row['state']['cycles']==0
            functional.append(dict(hz=hz,mode=mode,aggregate=row))
    body=run('negative-corrupt-r7','corrupt',16000000,'commit','aggregate',32,1)
    assert 'actual.regs,receipt.regs' in body;negative.append(dict(name='corrupt-r7',detected=True,marker='actual.regs,receipt.regs'))
    if not a.functional_only:
        for mode in ('commit','abort','prefix'):
            for pair in range(7):
                rows={}
                for variant in (('separate','aggregate') if pair%2==0 else ('aggregate','separate')):
                    rows[variant]=run('measured-'+mode+'-'+str(pair)+'-'+variant,'fast',16000000,mode,variant,2048)
                same(rows['separate'],rows['aggregate']);pairs.append(dict(mode=mode,pair=pair,ratio=rows['separate']['state']['wallNs']/rows['aggregate']['state']['wallNs'],**rows));save(out/'pairs.json',pairs)
    summary=[]
    for mode in ('commit','abort','prefix'):
        rows=[row for row in pairs if row['mode']==mode]
        if rows:summary.append(dict(mode=mode,pairs=7,medianRatio=statistics.median(row['ratio'] for row in rows),medianAggregateNsPerBlock=statistics.median(row['aggregate']['state']['wallNs']/2048 for row in rows)))
    native=read(builds['fast']['nativeReport']);tool=Path(native['sdkRoot'])/'bin/objdump.exe';inputs[str(tool)]=sha(tool);metadata={}
    parent=read(root/'native-v2-parent.json')
    for key,dll in {'parent':parent['provider'],**{key:report['provider'] for key,report in builds.items()}}.items():
        text=subprocess.check_output([str(tool),'-p',dll]).decode();section=text.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata[key]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',text))),resource={key:value for key,value in inspect(dll).items() if key!='path'})
    assert len(metadata['parent']['exports'])==205
    for key in builds:
        assert sorted(metadata[key]['exports'])==sorted(metadata['parent']['exports']+[('205','206','lq_test_checkpoint_run')])
        assert metadata[key]['imports']==metadata['parent']['imports'] and metadata[key]['resource']==metadata['parent']['resource']
    if a.verify_existing:assert len(commands)==len(observed)
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,functional=functional,pairs=pairs,summary=summary,negativeControls=negative,metadata=metadata,
        functionalProcesses=30,measuredWindows=2*len(pairs),postBeginFailuresReturnLiveToken=True,fullRamRegistersClockCompared=True,
        originalExportsPreserved=205,privateExtraExports=1,coreSchedulerIntegration=False,productionPromotion=False,irqThroughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=30,measuredWindows=2*len(pairs),summary=summary)))


if __name__=='__main__':main()
