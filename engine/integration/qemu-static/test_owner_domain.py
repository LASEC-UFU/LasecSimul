"""Compare closed-domain unit/bulk execution to the complete Core IRQ oracle.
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
    for name in ('build','reference','provider','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--pairs',type=int,default=0);p.add_argument('--no-deadline-cache',action='store_true');a=p.parse_args();assert 0<=a.pairs<=11
    read=lambda f:json.loads(Path(f).read_text());build=read(a.build);reference=read(a.reference);assert build['passed'] and build['ownerDomainExperiment'] and reference['passed'];protected={}
    for report in (build,reference):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    baseline=next(row['candidate'] for row in reference['functional'] if row['backend']=='exclusive')
    expected=read(baseline['command'][-1]);trace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    a.output.mkdir(parents=True,exist_ok=False);commands=[];functional=[];measurements=[];artifacts={}
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(reference['environment'])
    if a.no_deadline_cache:env['LQEMU_TEST_DOMAIN_NO_DEADLINE_CACHE']='1'
    def run(name,quantum,snapshot):
        state=a.output/(name+'-state.json');log=a.output/(name+'.log')
        if quantum:
            cmd=[build['binaries']['domain'],str(a.provider.resolve()),*baseline['command'][2:4],'100','100',str(quantum),'4',str(int(snapshot))]
            if snapshot:cmd.append(str(state))
        else:
            # Same uninstrumented current-Core binary as the golden snapshot.
            core=read(next(Path(f) for f in reference['protected'] if Path(f).parent.name=='minimum-4-v1' and Path(f).name=='report.json'))
            cmd=[core['binaries']['benchmark'],str(a.provider.resolve()),*baseline['command'][2:10],'exclusive']
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log));commands.append(row);save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert not r.returncode,(name,body[-2500:])
        marker='ownerDomain=' if quantum else 'checkedIrqBench='
        result=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith(marker)))
        assert result['passed'] and result['interrupts']==10000 and result['affinityRestored'] and result['shutdownCompleted'];row.update(result)
        if snapshot:
            value=read(state);artifacts[str(state.resolve())]=sha(state)
            assert value==expected,name+' complete CPU/RAM/clock differed'
            actual=[x for x in body.splitlines() if x.startswith('irqMmio=')];assert actual==trace,name+' MMIO/timestamps differed'
        return row
    for quantum in (1,64):functional.append(run('functional-'+str(quantum),quantum,True))
    for pair in range(a.pairs):
        for label,quantum in ([('core',0),('unit',1),('bulk',64)] if pair%2==0 else [('bulk',64),('unit',1),('core',0)]):
            row=run(str(pair)+'-'+label,quantum,False);measurements.append(dict(pair=pair,variant=label,**row));save(a.output/'measurements.json',measurements)
    summary={}
    if measurements:
        rates={label:[next(x['achievedFactor'] for x in measurements if x['pair']==i and x['variant']==label) for i in range(a.pairs)] for label in ('core','unit','bulk')}
        summary=dict(medians={label:statistics.median(values) for label,values in rates.items()},
            bulkToCore=statistics.median([a/b for a,b in zip(rates['bulk'],rates['core'])]),bulkToUnit=statistics.median([a/b for a,b in zip(rates['bulk'],rates['unit'])]))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.reference,a.provider)},
        protected=protected,artifacts=artifacts,commands=commands,functional=functional,measurements=measurements,statistics=summary,
        completeCpuRamClockAndMmioCompared=True,deadlineCacheEnabled=not a.no_deadline_cache,realCoreTimerRccAdapter=True,closedWorldExperiment=True,productSchedulerIntegrated=False,
        asynchronousRecoveryCertified=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=summary)))


if __name__=='__main__':main()
