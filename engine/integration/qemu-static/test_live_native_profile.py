"""Validate profiled native layers and summarize inclusive sampled phases.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from test_service_api import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','build','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());native=read(a.native);build=read(a.build);reference=read(a.reference)
    assert native['passed'] and build['passed'] and reference['passed'];protected={}
    for report in (build,reference):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    baseline=next(x for x in reference['functional'] if x['backend']=='exclusive')['candidate']
    expected=read(baseline['command'][-1]);expectedTrace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    a.output.mkdir(parents=True,exist_ok=False);commands=[];results=[];artifacts={}
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(reference['environment'])
    for variant,stride in (('fast',67),('stride-sixty-one',61)):
        report=a.native.parent/variant/'report.json';verify(read(report));protected[str(report.resolve())]=sha(report)
        for repeat in range(3):
            snapshot=repeat==0;name=variant+'-'+str(repeat);state=a.output/(name+'-state.json');log=a.output/(name+'.log')
            cmd=[build['binaries']['traced' if snapshot else 'benchmark'],native['providers'][variant],*baseline['command'][2:-1]]
            if snapshot:cmd.append(str(state))
            with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
            commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
            body=log.read_text(errors='replace');assert not r.returncode,(name,body[-2500:])
            bench=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('checkedIrqBench=')))
            assert bench['passed'] and bench['interrupts']==10000 and bench['affinityRestored'] and bench['shutdownCompleted']
            if snapshot:
                assert read(state)==expected,name+' complete state differed'
                assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==expectedTrace,name+' MMIO differed'
                artifacts[str(state.resolve())]=sha(state)
            profiles=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('liveNativeProfile=')]
            assert len(profiles)==1;profile=profiles[0];assert profile['stride']==stride and profile['frequency']>0
            phases=profile['phases'];assert len(phases)==54 and phases['capture']['calls']>19000
            categories=[phases[name] for name in ('futureMmioTcg','futureOtherTcg','normalMmioTcg','normalOtherTcg')]
            for key in ('calls','samples','ticks'):assert sum(row[key] for row in categories)==phases['tcgExecute'][key]
            assert sum(value['calls'] for name,value in phases.items() if name.startswith('op') and name!='operationBegin')==phases['dispatchAll']['calls']
            assert phases['normalMmioTcg']['calls']>19000 and phases['opGet']['calls']>50000
            def mean(value):return value['ticks']*1e9/profile['frequency']/value['samples'] if value['samples'] else 0
            floor=mean(phases['emptyPair']);assert phases['emptyPair']['samples']>100
            for value in phases.values():value.update(meanSampleNs=mean(value),calibratedMeanNs=max(0,mean(value)-floor))
            results.append(dict(variant=variant,repeat=repeat,traced=snapshot,emptyPairNs=floor,profile=profile))
    untraced=[row for row in results if not row['traced']]
    summary={name:(statistics.median(row['profile']['phases'][name]['calibratedMeanNs'] for row in untraced)
        if all(row['profile']['phases'][name]['samples']>=32 for row in untraced) else None) for name in results[0]['profile']['phases']}
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,commands=commands,results=results,summaryNs=summary,artifacts=artifacts,protected=protected,
        inputs={str(x.resolve()):sha(x) for x in (Path(__file__),a.native,a.build,a.reference)},functionalProcesses=6,
        completeCpuRamClockAndMmioCompared=True,inclusiveNestedPhases=True,minimumSamplesPerProcessForSummary=32,
        throughputEvidence=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,summaryNs=summary)))


if __name__=='__main__':main()
