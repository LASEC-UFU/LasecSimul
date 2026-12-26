"""Compare generic NVIC, fixed NVIC and unit calls with equal full state.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import random
import statistics
import subprocess
from native_packet_sdk import environment,sha,save
from run_checkpoint_cost import differences
from test_context_retirement import verify


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','functional','client','reference','baseline','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();reports={name:json.loads(getattr(a,name).read_text()) for name in ('build','functional','client','reference','baseline')}
    build,functional,client,reference,baseline=(reports[name] for name in ('build','functional','client','reference','baseline'))
    assert all(report['passed'] for report in reports.values()) and functional['functionalProcesses']==470
    verify(baseline)
    for report in reports.values():
        for group in ('inputs','protected','artifacts','closures','generated','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(getattr(a,name).resolve()):sha(getattr(a,name)) for name in reports};inputs[str(Path(__file__).resolve())]=sha(__file__)
    descriptor=next(Path(file) for file in reference['inputs'] if file.endswith('.lqchip'));inputs[str(descriptor)]=sha(descriptor)
    env=environment(Path(client['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    artifacts={};commands=[];windows=[];triples=[];profiles=[]
    def window(name,variant,mode,quantum,units,profile=False):
        provider=baseline['provider'] if variant in ('unit','reference') else build['providers']['fast']
        state=out/(name+'.json');ram=out/(name+'.ram');log=out/(name+'.log')
        cmd=list(map(str,[client['executables']['msvc'],provider,descriptor,168000000,mode,quantum,units,1024,4,state,ram,'profile' if profile else 'none']))
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=str(log)));save(out/'commands.json',commands)
        assert not r.returncode,(name,r.returncode,log)
        data=json.loads(state.read_text());assert data['profiled']==profile and data['closed'] and data['affinityRestored']
        assert data['mmioCalls']==0 and data['ramBytes']==131072 and data['ramSnapshots']==2
        expected=json.loads(Path(reference['references']['168000000-'+str(units)]['file']).read_text())
        assert not differences(expected['state'],data,bytes.fromhex(expected['ramSnapshotsHex']),ram.read_bytes()),name
        for file in (state,ram,log):artifacts[str(file)]=sha(file)
        row=dict(name=name,variant=variant,mode=mode,quantum=quantum,units=units,wallNs=data['wallNs'],processCpuNs=data['processCpuNs'],
            nsPerBlock=data['wallNs']/data['blocks'],nsPerUnit=data['wallNs']/units,state=str(state),ram=str(ram),profiled=profile)
        windows.append(row);return row,data
    modes=('commit','prefix','replay','core');quanta=(1,16,64,256,1024)
    order=[(mode,quantum) for mode in modes for quantum in quanta];rng=random.Random(20261228)
    save(out/'plan.json',dict(repetitions=5,modes=modes,quanta=quanta,seed=20261227,ownerCpu=4,warmup=1024,
        unitsRule='min(32768,max(2048,quantum*512))',compileDuringThroughput=False,profileDuringThroughput=False))
    for repeat in range(5):
        rng.shuffle(order)
        for index,(mode,quantum) in enumerate(order):
            units=min(32768,max(2048,quantum*512));roles=['unit','reference','candidate']
            turn=(repeat+index)%3;roles=roles[turn:]+roles[:turn]
            if repeat%2:roles.reverse()
            members={}
            for role in roles:
                name='window-'+str(repeat)+'-'+mode+'-'+str(quantum)+'-'+role
                members[role],_=window(name,role,'single' if role=='unit' else mode,1 if role=='unit' else quantum,units)
            triples.append(dict(mode=mode,quantum=quantum,repeat=repeat,units=units,order=roles,
                captureSpeedup=members['reference']['wallNs']/members['candidate']['wallNs'],
                speedupAgainstUnit=members['unit']['wallNs']/members['candidate']['wallNs'],**members))
            save(out/'progress.json',dict(triples=len(triples),windows=len(windows),profiles=len(profiles)))
    for mode in modes:
        for variant in ('reference','candidate'):
            for repeat in range(3):
                row,data=window('profile-'+mode+'-'+variant+'-'+str(repeat),variant,mode,16,16384,True)
                phases={name:dict(calls=slot['calls'],meanNs=slot['nanoseconds']/slot['calls'] if slot['calls'] else None)
                    for name,slot in zip(('begin','run','resolve','coreCommit'),data['phases'])}
                profiles.append(dict(mode=mode,variant=variant,repeat=repeat,phases=phases,record=row))
    summary=[]
    for mode in modes:
        for quantum in quanta:
            rows=[row for row in triples if row['mode']==mode and row['quantum']==quantum]
            ratios=[row['captureSpeedup'] for row in rows]
            summary.append(dict(mode=mode,quantum=quantum,medianCaptureSpeedup=statistics.median(ratios),minCaptureSpeedup=min(ratios),maxCaptureSpeedup=max(ratios),
                medianAgainstUnit=statistics.median(row['speedupAgainstUnit'] for row in rows),
                medianCandidateNsPerBlock=statistics.median(row['candidate']['nsPerBlock'] for row in rows),
                medianReferenceNsPerBlock=statistics.median(row['reference']['nsPerBlock'] for row in rows)))
    for group in (inputs,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    for report in reports.values():
        for group in ('inputs','protected','artifacts','closures','generated','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    assert len(triples)==100 and len(profiles)==24 and len(windows)==324
    verify(baseline)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,triples=triples,windows=windows,profiles=profiles,summary=summary,
        measuredWindows=300,matchedTriples=100,profileProcesses=24,fullStateEqual=True,syntheticRamLoop=True,
        irq100kMeasured=False,productionGrantsChanged=False,providerPromoted=False))
    print(json.dumps(dict(passed=True,measuredWindows=300,matchedTriples=100,profileProcesses=24)))

if __name__=='__main__':main()
