"""Five-way frame ablation, comparing complete real-model state to Core.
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
    for name in ('build','native','baseline-native','reference','spin-reference','spin-build','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--pairs',type=int,default=7);p.add_argument('--allow-historical-reference-sources',action='store_true',
        help='Allow frozen reference reports whose source inputs no longer match the current checkout; still verify every referenced artifact hash')
    a=p.parse_args();assert 0<=a.pairs<=7
    read=lambda f:json.loads(Path(f).read_text());reports={name:read(getattr(a,name.replace('-','_'))) for name in ('build','native','baseline-native','reference','spin-reference','spin-build')};protected={}
    historical={'baseline-native','reference','spin-reference','spin-build'} if a.allow_historical_reference_sources else set()
    for name,report in reports.items():
        assert report['passed']
        for group in (('artifacts',) if name in historical else ('inputs','protected','artifacts')):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    for path in (a.native,a.baseline_native):verify(read(path.parent/'fast/report.json'))
    base=next(row['candidate'] for row in reports['reference']['functional'] if row['backend']=='exclusive')
    spin=next(row for row in reports['spin-reference']['commands'] if row['name']=='spin-core')
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};functional=[];measurements=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(reports['reference']['environment']);env['LQEMU_TEST_REQUIRE_OWNED_MMIO']='1'
    modes=('old','0','1','2','3','7','15')
    def run(name,mode,snapshot=False,spinRun=False):
        settings=env.copy();settings['LQEMU_TEST_STACK_FRAME_MODE']='0' if mode=='old' else mode
        state=a.output/(name+'-state.json');log=a.output/(name+'.log');provider=reports['baseline-native' if mode=='old' else 'native']['providers']['fast']
        firmware=reports['spin-build']['spinFirmware'] if spinRun else base['command'][3]
        warm='1' if spinRun else '100';measure='1' if spinRun else ('100' if snapshot else '1000')
        cmd=[reports['build']['binaries']['domain'],provider,base['command'][2],firmware,warm,measure,'1024' if spinRun else '64','4',str(int(snapshot))]
        if snapshot:cmd.append(str(state))
        with log.open('wb') as stream:r=subprocess.run(cmd,env=settings,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        row=dict(name=name,mode=mode,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log));commands.append(row);save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert not r.returncode and 'TCG contexts released' in body,(name,body[-2500:])
        metrics=json.loads(next(x.split('=',1)[1] for x in body.splitlines() if x.startswith('ownerDomain=')))
        assert metrics['passed'] and metrics['ownedMmioEnabled'] and metrics['persistentOwnerEnabled'];row.update(metrics)
        stats=metrics['stackFrame'];hits=stats['pushes']+stats['pops']
        if mode in ('old','0'):assert not hits and not stats['ramWords']
        else:
            assert stats['pushes']>0 and stats['pops']>0,(name,stats)
            assert not stats['fallbacks'] and stats['attempts']==hits,(name,stats)
            assert stats['ramWords']==8*hits and stats['permissionQueries']==hits*(1 if int(mode)&1 else 8),(name,stats)
        if snapshot:
            reference=spin if spinRun else base;assert read(state)==read(reference['command'][-1]),name+' complete state'
            assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==[x for x in Path(reference['log']).read_text().splitlines() if x.startswith('irqMmio=')],name+' MMIO'
            artifacts[str(state.resolve())]=sha(state)
        return row
    for mode in modes:
        functional.append(run('functional-'+mode,mode,True));functional.append(run('spin-'+mode,mode,True,True))
    for pair in range(a.pairs):
        order=list(modes[pair%len(modes):]+modes[:pair%len(modes)])
        if pair%2:order.reverse()
        for mode in order:
            measurements.append(dict(pair=pair,**run(str(pair)+'-'+mode,mode)));save(a.output/'measurements.json',measurements)
    medians={mode:statistics.median(x['achievedFactor'] for x in measurements if x['mode']==mode) for mode in modes} if a.pairs else {}
    comparisons={}
    if a.pairs:
        for mode,baseline in (('0','old'),('1','0'),('2','0'),('3','0'),('3','old'),('3','1'),('3','2'),('7','3'),('7','old'),('15','7'),('15','3'),('15','old')):
            ratios=[next(x['achievedFactor'] for x in measurements if x['pair']==i and x['mode']==mode)/next(x['achievedFactor'] for x in measurements if x['pair']==i and x['mode']==baseline) for i in range(a.pairs)]
            comparisons[mode+'/'+baseline]=dict(ratios=ratios,medianPairedRatio=statistics.median(ratios))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.native,a.baseline_native,a.reference,a.spin_reference,a.spin_build)},
        protected=protected,artifacts=artifacts,commands=commands,functional=functional,measurements=measurements,
        statistics=dict(medianFactors=medians,comparisons=comparisons),measuredWindows=len(modes)*a.pairs,measuredWindowVirtualNs=1000000000,
        completeCpuRamClockAndMmioCompared=True,spinComparedToCore=True,frameCountersReconciled=True,sameBinary=True,
        frameAblationsUseSameProvider=True,priorProviderDirectComparison=True,
        historicalReferenceSourcesAllowed=bool(a.allow_historical_reference_sources),
        historicalReferenceReports=sorted(historical),productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,medianFactors=medians,comparisons=comparisons)))


if __name__=='__main__':main()
