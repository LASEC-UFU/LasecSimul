"""Pair complete-state checkpoint windows on the fixed native provider/client.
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
from test_service_api import ROOT


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('build','functional-fast','functional-diagnostic','client','reference','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--repetitions',type=int,default=7)
    parser.add_argument('--quanta',type=int,nargs='+',default=(16,64,256))
    parser.add_argument('--modes',nargs='+',choices=('commit','prefix','replay','core'),default=('prefix','core'))
    args=parser.parse_args();assert args.repetitions>=7
    paths={name:getattr(args,name.replace('-','_')).resolve() for name in ('build','functional-fast','functional-diagnostic','client','reference')}
    reports={name:json.loads(file.read_text()) for name,file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    build,client,reference=(reports[name] for name in ('build','client','reference'))
    native=json.loads(Path(build['nativeReport']).read_text());verify(native)
    for name in ('functional-fast','functional-diagnostic'):
        assert reports[name]['functionalProcesses']==232 and len(reports[name]['abiCases'])==8
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file):sha(file) for file in paths.values()};inputs[str(Path(__file__).resolve())]=sha(__file__)
    inputs[str(Path(__file__).with_name('run_checkpoint_cost.py'))]=sha(Path(__file__).with_name('run_checkpoint_cost.py'))
    historical={}
    for name,report in reports.items():
        groups=('artifacts','closures','reusedObjects') if name in ('client','reference') else ('inputs','generated','artifacts','closures','reusedObjects')
        for group in groups:
            for file,digest in report.get(group,{}).items():
                actual=sha(file)
                if actual!=digest and name in ('client','reference') and group!='artifacts':
                    path=Path(file);assert path.is_relative_to(ROOT) and path.suffix in ('.cpp','.hpp','.h','.c','.py','.txt','.inc','.cmake'),file
                    historical[file]=dict(recordedSha256=digest,currentSha256=actual)
                else:assert actual==digest,(name,file)
        if name in ('client','reference'):
            for file,digest in report.get('inputs',{}).items():
                actual=sha(file)
                if actual!=digest:
                    path=Path(file);assert path.is_relative_to(ROOT) and path.suffix in ('.cpp','.hpp','.h','.c','.py','.txt'),file
                    historical[file]=dict(recordedSha256=digest,currentSha256=actual)
    descriptor=next(Path(file) for file in reference['inputs'] if file.endswith('.lqchip'))
    executable=Path(client['executables']['msvc']);assert sha(executable)==client['artifacts'][str(executable)]
    inputs[str(descriptor)]=sha(descriptor);inputs[str(executable)]=sha(executable)
    env=environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    artifacts={};commands=[];measurements=[];pairs=[];profiles=[];units=8192
    expected=reference['references']['168000000-'+str(units)]
    expected_state=json.loads(Path(expected['file']).read_text())
    def window(name,variant,mode,quantum,profile=False):
        state=out/(name+'.json');ram=out/(name+'.ram');log=out/(name+'.log')
        provider=native['provider'] if variant=='reference' else build['providers']['fast']
        command=list(map(str,[executable,provider,descriptor,168000000,mode,quantum,units,1024,4,state,ram,'profile' if profile else 'none']))
        with log.open('wb') as stream:result=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,returncode=result.returncode,log=str(log)));save(out/'commands.json',commands)
        assert not result.returncode,log
        data=json.loads(state.read_text());assert data['profiled']==profile and data['closed'] and data['affinityRestored']
        assert data['mmioCalls']==0 and data['ramBytes']==131072 and data['ramSnapshots']==2
        assert not differences(expected_state['state'],data,bytes.fromhex(expected_state['ramSnapshotsHex']),ram.read_bytes()),name
        for file in (state,ram,log):artifacts[str(file)]=sha(file)
        row=dict(name=name,variant=variant,mode=mode,quantum=quantum,units=units,wallNs=data['wallNs'],
            nsPerBlock=data['wallNs']/data['blocks'],state=str(state),ram=str(ram),profiled=profile)
        measurements.append(row);return row,data
    plan=[(mode,quantum) for mode in args.modes for quantum in args.quanta];rng=random.Random(20261229)
    save(out/'plan.json',dict(repetitions=args.repetitions,modes=args.modes,quanta=args.quanta,units=units,
        seed=20261229,ownerCpu=4,warmup=1024,compileDuringThroughput=False,profileDuringThroughput=False))
    for repeat in range(args.repetitions):
        rng.shuffle(plan)
        for index,(mode,quantum) in enumerate(plan):
            order=('reference','candidate') if (repeat+index)%2==0 else ('candidate','reference');members={}
            for variant in order:members[variant],_=window(f'window-{repeat}-{mode}-{quantum}-{variant}',variant,mode,quantum)
            pairs.append(dict(repeat=repeat,mode=mode,quantum=quantum,order=order,
                speedup=members['reference']['wallNs']/members['candidate']['wallNs'],**members))
            save(out/'progress.json',dict(pairs=len(pairs),windows=len(measurements),profiles=len(profiles)))
    # Wrapper profiling is separate and follows every throughput window.
    for mode in args.modes:
        for variant in ('reference','candidate'):
            for repeat in range(3):
                row,data=window(f'profile-{mode}-{variant}-{repeat}',variant,mode,16,True)
                phases={name:dict(calls=slot['calls'],meanNs=slot['nanoseconds']/slot['calls'] if slot['calls'] else None)
                        for name,slot in zip(('begin','run','resolve','coreCommit'),data['phases'])}
                profiles.append(dict(mode=mode,variant=variant,repeat=repeat,phases=phases,record=row))
    summary=[]
    for mode in args.modes:
        for quantum in args.quanta:
            group=[row for row in pairs if row['mode']==mode and row['quantum']==quantum]
            ratios=[row['speedup'] for row in group]
            summary.append(dict(mode=mode,quantum=quantum,medianSpeedup=statistics.median(ratios),minSpeedup=min(ratios),maxSpeedup=max(ratios),
                fasterPairs=sum(ratio>1 for ratio in ratios),medianCandidateNsPerBlock=statistics.median(row['candidate']['nsPerBlock'] for row in group)))
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    verify(native)
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,measurements=measurements,
        pairs=pairs,profiles=profiles,summary=summary,historicalSourceDifferences=historical,
        throughputWindows=len(pairs)*2,profileProcesses=len(profiles),fullStateAndRamEqual=True,
        productionProviderPromoted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,summary=summary,throughputWindows=len(pairs)*2,profileProcesses=len(profiles))))


if __name__=='__main__':main()
