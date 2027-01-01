"""Validate sampled owner phases against full Core state; no speed claim.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from test_service_api import sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build67','build61','reference','provider','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());builds={stride:read(getattr(a,'build'+str(stride))) for stride in (67,61)};reference=read(a.reference);assert reference['passed'];protected={}
    for report in (*builds.values(),reference):
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    baseline=next(row['candidate'] for row in reference['functional'] if row['backend']=='exclusive');expected=read(baseline['command'][-1])
    trace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};results=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(reference['environment']);env['LQEMU_TEST_REQUIRE_OWNED_MMIO']='1'
    for stride,build in builds.items():
        assert build['diagnosticOnly'] and not build['throughputEvidence'] and build['domainProfileStride']==stride
        for repeat in range(3):
            snapshot=repeat==0;name=str(stride)+'-'+str(repeat);state=a.output/(name+'-state.json');log=a.output/(name+'.log')
            cmd=[build['binaries']['domain'],str(a.provider.resolve()),*baseline['command'][2:4],'100','100','64','4',str(int(snapshot))]
            if snapshot:cmd.append(str(state))
            with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
            commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
            body=log.read_text(errors='replace');assert not r.returncode,(name,body[-2000:])
            metrics=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('ownerDomain=')))
            assert metrics['passed'] and metrics['ownedMmioEnabled'] and metrics['runs']==metrics['idles']==metrics['interrupts']==10000
            profiles=[json.loads(x.split('=',1)[1]) for x in body.splitlines() if x.startswith('ownedDomainProfile=')]
            # MSVC initializes this diagnostic TLS object on helper threads
            # too. Retain/verify their empty records; select only the owner.
            empty=[row for row in profiles if not row['phases']['advance']['calls']]
            assert all(all(not value['calls'] and not value['samples'] and not value['sampleNs'] for value in row['phases'].values()) for row in empty)
            profiles=[row for row in profiles if row not in empty];assert len(profiles)==1
            profile=profiles[0];phases=profile['phases'];assert profile['stride']==stride and len(phases)==19
            assert phases['nativeRun']['calls']>=19999 and phases['modelWrite']['calls']==metrics['mmioLifetime']==20006
            assert phases['nativeIrq']['calls']+phases['ownedIrq']['calls']==metrics['irqChangesLifetime']==39998
            assert phases['deadlineScan']['calls']==metrics['deadlineScansLifetime']==40006
            assert phases['ownedLimit']['calls']==metrics['ownedLimitsLifetime']==20000
            def mean(value):return value['sampleNs']/value['samples'] if value['samples'] else 0
            floor=mean(phases['emptyPair']);assert phases['emptyPair']['samples']>=32
            for value in phases.values():value.update(meanSampleNs=mean(value),calibratedMeanNs=max(0,mean(value)-floor))
            if snapshot:
                assert read(state)==expected and [x for x in body.splitlines() if x.startswith('irqMmio=')]==trace
                artifacts[str(state.resolve())]=sha(state)
            results.append(dict(stride=stride,repeat=repeat,traced=snapshot,profile=profile,metrics=metrics,emptyPairNs=floor))
    rows=[row for row in results if not row['traced']]
    summary={name:(statistics.median(row['profile']['phases'][name]['calibratedMeanNs'] for row in rows)
        if all(row['profile']['phases'][name]['samples']>=32 for row in rows) else None) for name in rows[0]['profile']['phases']}
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build67,a.build61,a.reference,a.provider)},
        protected=protected,artifacts=artifacts,commands=commands,results=results,summaryNs=summary,functionalProcesses=6,
        completeCpuRamClockAndMmioCompared=True,inclusiveNestedPhases=True,minimumSamplesPerProcessForSummary=32,
        diagnosticOnly=True,throughputEvidence=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,summaryNs=summary)))


if __name__=='__main__':main()
