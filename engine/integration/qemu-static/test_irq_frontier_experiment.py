"""Compare a private read-only planner with the same Core's IRQ reference.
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
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('build','baseline','reference','provider','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--functional-only',action='store_true')
    parser.add_argument('--verify-receipt',action='store_true',help='Compare every aggregate receipt with separate native queries; never timed')
    parser.add_argument('--pairs',type=int,default=7)
    args=parser.parse_args();assert 1<=args.pairs<=21
    assert not args.verify_receipt or args.functional_only
    reports={name:json.loads(path.read_text(encoding='utf-8')) for name,path in
             (('candidate',args.build),('baseline',args.baseline),('fixture',args.reference))}
    protected={str(path.resolve()):sha(path) for path in (args.build,args.baseline,args.reference,args.provider)}
    for name in ('candidate','baseline'):
        report=reports[name];assert report['passed'] and report['currentCoreObjectGraph']
        for file,digest in report['artifacts'].items():assert sha(file)==digest,file;protected[file]=digest
    assert reports['candidate']['readOnlyFrontierExperiment'] and not reports['candidate']['productionPromotion']
    template=next(row['command'] for row in reports['fixture']['commands'] if row['name']=='0-exclusive-reference')
    for file in template[2:4]:protected[file]=sha(file)
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(Path(__file__).resolve()):sha(__file__)};commands=[];functional=[];measurements=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))}
    settings=dict(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    if args.verify_receipt:settings['LQEMU_TEST_VERIFY_RUN_RECEIPT']='1'
    env.update(settings)
    def run(name,variant,backend,snapshot=False):
        state=out/(name+'-state.json')
        command=[reports[variant]['binaries']['traced' if snapshot else 'benchmark'],str(args.provider.resolve()),*template[2:10],backend]
        if snapshot:command.append(str(state))
        log=out/(name+'.log')
        with log.open('wb') as stream:
            process=subprocess.run(command,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,command=command,returncode=process.returncode,log=str(log),sha256=sha(log))
        commands.append(row);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert not process.returncode,(name,body[-2500:])
        result=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
        assert result['passed'] and result['interrupts']==10000 and result['affinityRestored'] and result['shutdownCompleted']
        assert result['measuredVirtualNs']==result['warmupNs']==100000000 and not result['profileEnabled']
        row.update(result)
        planning=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('irqReadOnlyPlan=')]
        if variant=='candidate' and planning:
            assert len(planning)==1
            row['planning']=planning[0]
            assert planning[0]['grantRuns']==planning[0]['blocks']
            if backend=='exclusive':assert planning[0]['blocks']>0 and planning[0]['predictedUnits']>planning[0]['blocks']
            else:assert planning[0]['calls']==planning[0]['blocks']==0
        if snapshot:row['stateSha256']=sha(state)
        return row,body
    for backend in ('exclusive','service'):
        original,originalLog=run('functional-'+backend+'-baseline','baseline',backend,True)
        candidate,candidateLog=run('functional-'+backend+'-candidate','candidate',backend,True)
        states=[json.loads((out/('functional-'+backend+'-'+name+'-state.json')).read_text()) for name in ('baseline','candidate')]
        assert states[0]==states[1],backend+' RAM differed'
        traces=[[line for line in log.splitlines() if line.startswith('irqMmio=')] for log in (originalLog,candidateLog)]
        assert traces[0] and traces[0]==traces[1],backend+' MMIO differed'
        functional.append(dict(backend=backend,mmioLines=len(traces[0]),reference=original,candidate=candidate,ramEqual=True))
        save(out/'functional.json',functional)
    if not args.functional_only:
        for pair in range(args.pairs):
            for backend in ('exclusive','service'):
                for variant in (('baseline','candidate') if pair%2==0 else ('candidate','baseline')):
                    row,_=run(str(pair)+'-'+backend+'-'+variant,variant,backend)
                    measurements.append(dict(pair=pair,variant=variant,backendName=backend,**row))
                    save(out/'measurements.json',measurements)
    statisticsByBackend={}
    for backend in ('exclusive','service'):
        if not measurements:break
        ratios=[];candidate=[]
        for pair in range(args.pairs):
            group={r['variant']:r for r in measurements if r['pair']==pair and r['backendName']==backend}
            ratios.append(group['candidate']['achievedFactor']/group['baseline']['achievedFactor'])
            candidate.append(group['candidate']['achievedFactor'])
        statisticsByBackend[backend]=dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(candidate))
    for group in (inputs,protected):
        for file,digest in group.items():assert sha(file)==digest,file
    report=dict(passed=True,inputs=inputs,protected=protected,commands=commands,functional=functional,
        measurements=measurements,statistics=statisticsByBackend,environment=settings,
        readOnlyFrontierExperiment=True,productionPromotion=False,fullAuditComplete=False,
        registerSnapshotCompared=False,asynchronousInputsCertified=False)
    report['aggregateReceiptsComparedWithSeparateQueries']=args.verify_receipt
    save(out/'report.json',report);print(json.dumps(dict(passed=True,statistics=statisticsByBackend)))


if __name__=='__main__':main()
