"""Three-way paired IRQ campaign plus spin, owner and exit controls.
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
    for name in ('build','native','reference','spin-reference','spin-build','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text())
    reports={name:read(getattr(a,name.replace('-','_'))) for name in ('build','native','reference','spin-reference','spin-build')};protected={}
    for report in reports.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    for name in ('fast','no-exit-epoch'):verify(read(a.native.parent/name/'report.json'))
    base=next(row['candidate'] for row in reports['reference']['functional'] if row['backend']=='exclusive')
    spin=next(row for row in reports['spin-reference']['commands'] if row['name']=='spin-core')
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};functional=[];measurements=[];controls=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(reports['reference']['environment'])
    env['LQEMU_TEST_REQUIRE_OWNED_MMIO']='1'
    modes=('public','persistent','combined')
    def run(name,mode,snapshot=False,spinRun=False,control=False,variant='fast'):
        settings=env.copy();state=a.output/(name+'-state.json');log=a.output/(name+'.log')
        if mode=='public':settings['LQEMU_TEST_DOMAIN_PUBLIC_CALLS']='1'
        if mode=='persistent':settings['LQEMU_TEST_DOMAIN_KEEP_SYNCS']='1'
        if control:settings['LQEMU_TEST_PERSISTENT_CONTROLS']='1'
        duration='1' if spinRun else '100';firmware=reports['spin-build']['spinFirmware'] if spinRun else base['command'][3]
        cmd=[reports['build']['binaries']['domain'],reports['native']['providers'][variant],base['command'][2],firmware,
            duration,duration,'1024' if spinRun else '64','4',str(int(snapshot))]
        if snapshot:cmd.append(str(state))
        with log.open('wb') as stream:r=subprocess.run(cmd,env=settings,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,mode=mode,variant=variant,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log),
            environment={k:v for k,v in settings.items() if k.startswith(('LQEMU','LASECSIMUL_LQEMU'))})
        commands.append(row);save(a.output/'commands.json',commands);body=log.read_text(errors='replace')
        assert 'TCG contexts released' in body,(name,body[-2500:])
        if variant!='fast':
            assert r.returncode==1 and 'm_ownerApi->enter' in body,(name,body[-2500:])
            controls.append(dict(name=name,missingExitEpochDetected=True,cleanShutdown=True));return row
        assert not r.returncode,(name,body[-2500:])
        metrics=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('ownerDomain=')))
        assert metrics['passed'] and metrics['ownedMmioEnabled'] and metrics['persistentOwnerEnabled']==(mode!='public')
        assert metrics['ownerEntriesLifetime']==(0 if mode=='public' else 2)
        if mode!='public':assert metrics['ownerOperationsLifetime']>0
        row.update(metrics)
        if snapshot:
            reference=spin if spinRun else base;assert read(state)==read(reference['command'][-1]),name+' full state'
            actualTrace=[x for x in body.splitlines() if x.startswith('irqMmio=')]
            expectedTrace=[x for x in Path(reference['log']).read_text().splitlines() if x.startswith('irqMmio=')]
            assert actualTrace==expectedTrace,name+' MMIO trace';artifacts[str(state.resolve())]=sha(state)
        return row
    for mode in modes:
        functional.append(run('functional-'+mode,mode,True))
        functional.append(run('spin-'+mode,mode,True,True))
    run('owner-controls','combined',control=True)
    run('missing-exit-epoch','combined',control=True,variant='no-exit-epoch')
    for pair in range(7):
        # Rotate first/second/third positions, reversing alternate rounds.
        order=list(modes[pair%3:]+modes[:pair%3])
        if pair%2:order.reverse()
        for mode in order:
            measurements.append(dict(pair=pair,**run(str(pair)+'-'+mode,mode)));save(a.output/'measurements.json',measurements)
    def ratios(candidate,baseline):
        return [next(x['achievedFactor'] for x in measurements if x['pair']==i and x['mode']==candidate)/
            next(x['achievedFactor'] for x in measurements if x['pair']==i and x['mode']==baseline) for i in range(7)]
    comparison={candidate+'/'+baseline:dict(ratios=values,medianPairedRatio=statistics.median(values))
        for candidate,baseline in (('persistent','public'),('combined','public'),('combined','persistent')) for values in (ratios(candidate,baseline),)}
    medians={mode:statistics.median(x['achievedFactor'] for x in measurements if x['mode']==mode) for mode in modes}
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.native,a.reference,a.spin_reference,a.spin_build)},
        protected=protected,artifacts=artifacts,commands=commands,functional=functional,controls=controls,measurements=measurements,
        statistics=dict(medianFactors=medians,comparisons=comparison),measuredWindows=21,sameBinaryAndProvider=True,
        completeCpuRamClockAndMmioCompared=True,spinComparedToCore=True,boundedOwnerReentryWrongThreadAndMmioRefusals=True,
        exitEpochControlDetected=True,closedWorldExperiment=True,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,medianFactors=medians,comparisons=comparison)))


if __name__=='__main__':main()
