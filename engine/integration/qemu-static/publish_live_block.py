"""Verify and archive two-plane live executor evidence with exact sources.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import difflib
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify


def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))
ROOT=Path(__file__).resolve().parents[3]


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','native','clients','functional','candidate','irq','startup','diagnostic','counter-control','ablation','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--persistent',action='store_true')
    a=p.parse_args();root=a.experiment.resolve();native=read(a.native);clients=read(a.clients);functional=read(a.functional);irq=read(a.irq);candidate=read(a.candidate)
    extras={name:read(getattr(a,name.replace('-','_'))) for name in ('startup','diagnostic','counter-control','ablation')}
    assert native['passed'] and clients['passed'] and functional['passed'] and irq['passed'] and candidate['passed']
    assert functional['functionalProcesses']==48 and len(functional['negativeControls'])==3 and len(functional['commands'])==51
    assert all(row['detected'] for row in functional['negativeControls'])
    assert irq['livePrefixExperiment'] and irq['registerSnapshotCompared'] and len(irq['functional'])==2
    assert len(irq['measurements'])==28 and len(irq['commands'])==32
    for report in (native,clients,functional,irq,candidate):
        for group in ('inputs','protected','artifacts','generated'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    for report in extras.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for command in report.get('commands',[]):
            assert not command['returncode'] and sha(command['log'])==command['sha256']
            if 'stateSha256' in command:assert sha(Path(command['log']).with_name(command['name']+'-state.json'))==command['stateSha256']
    assert extras['startup']['processes']==100 and extras['startup']['diagnosticCounterClockCompared']
    assert not extras['diagnostic']['measurements'] and extras['diagnostic']['aggregateReceiptsComparedWithSeparateQueries']
    assert extras['counter-control']['negativeDetected'] and extras['counter-control']['returncode']==1
    assert sha(extras['counter-control']['log'])==extras['counter-control']['sha256']
    assert len(extras['ablation']['measurements'])==28 and len(extras['ablation']['functional'])==2
    for backend in ('exclusive','service'):
        ratios=[];values=[]
        for pair in range(7):
            rows={row['variant']:row for row in extras['ablation']['measurements'] if row['pair']==pair and row['backendName']==backend}
            assert set(rows)=={'candidate','baseline'}
            ratios.append(rows['candidate']['achievedFactor']/rows['baseline']['achievedFactor']);values.append(rows['candidate']['achievedFactor'])
        assert extras['ablation']['statistics'][backend]==dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(values))
    assert len(native['metadata']['reference']['exports'])==205
    for name in native['providers']:
        verify(read(a.native.parent/name/'report.json'))
        m=native['metadata'][name];ref=native['metadata']['reference']
        assert sorted(m['exports'])==sorted(ref['exports']+[['205','206','lq_test_live_block_api']])
        assert m['imports']==ref['imports'] and m['resource']==ref['resource']
    assert set(native['rebuiltUnitsPerVariant'].values())=={4 if a.persistent else 3}
    for report in (functional,irq):
        for command in report['commands']:
            assert command['returncode']==command.get('expected',0) and sha(command['log'])==command['sha256']
            if 'stateSha256' in command:assert sha(Path(command['log']).with_name(command['name']+'-state.json'))==command['stateSha256']
    for row in functional['functional']:
        base=row['baseline'];current=row['candidate']
        for data in (base,current):
            assert read(data['stateFile'])==data['state'] and sha(data['ramFile'])==data['ramSha256']
            raw=Path(data['ramFile']).read_bytes();assert len(raw)==128*1024+data['state']['snapshotBytes'] and raw[128*1024:128*1024+7]==b'LQARMSS'
        assert base['state']==current['state'] and Path(base['ramFile']).read_bytes()==Path(current['ramFile']).read_bytes()
    for command in functional['commands']:
        if command['expected']==0 and command['name'].endswith('-candidate'):
            body=Path(command['log']).read_text(encoding='utf-8')
            assert 'livePrefixSelftest=nvicBytes:4864,onlyObjectRefIgnored:24-28,live-untouched' in body
    recomputed={}
    for backend in ('exclusive','service'):
        ratios=[];values=[]
        for pair in range(7):
            rows={row['variant']:row for row in irq['measurements'] if row['pair']==pair and row['backendName']==backend}
            assert set(rows)=={'candidate','baseline'}
            ratios.append(rows['candidate']['achievedFactor']/rows['baseline']['achievedFactor']);values.append(rows['candidate']['achievedFactor'])
        recomputed[backend]=dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(values))
    assert recomputed==irq['statistics']
    for row in irq['commands']:
        if row.get('live'):
            stats=row['live'];assert stats['opened']==stats['accepted']+stats['aborted'] and stats['accepted']>0
    evidence=dict(passed=True,functionalProcesses=48,negativeControls=3,irqFunctionalProcesses=4,measuredWindows=28,statistics=recomputed,
        publicNativeSnapshotsCompared=True,fullRamRegistersClockMmioCompared=True,twoMemoryPlanes=True,
        normalCommitHasNoRollback=True,liveCommitHasNoGuestReplay=True,persistentWriteTracking=a.persistent,
        originalExportsPreserved=205,privateExtraExports=1,nativeUnitsRebuiltPerVariant=4 if a.persistent else 3,
        productionPromotion=False,closedStaticIrqFixtureOnly=True,asynchronousRecovery=False,observerClosureCertified=False,
        startupProcesses=100,diagnosticIrqProcesses=4,corruptedAggregateCounterDetected=True,
        counterAblationMeasuredWindows=28,counterAblationStatistics=extras['ablation']['statistics'],
        target3xAchieved=False,fullAuditComplete=False,coreGraphIncludesPendingSharedMemory=True)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'native/report.json',a.native)
        for name in native['providers']:add(z,'native/'+name+'/report.json',a.native.parent/name/'report.json')
        for file in native['generated']:
            path=Path(file)
            if path.name=='cputlb.c':
                # Archive only our changes to this external body. The exact
                # original and generated bodies remain bound by source hashes.
                plan=read(native['plan']) if 'plan' in native else read(Path(next(file for file in native['inputs'] if file.endswith('plan.json'))))
                original=next(Path(row['original']) for rows in plan['variants'].values() for row in rows if Path(row['source'])==path)
                patch=''.join(difflib.unified_diff(original.read_text().splitlines(True),path.read_text().splitlines(True),fromfile='original/cputlb.c',tofile='private/cputlb.c'))
                blob(z,path.relative_to(root).as_posix()+'.patch',patch.encode())
            elif path.suffix in ('.c','.h','.inc','.def'):add(z,path.relative_to(root).as_posix(),path)
        add(z,'clients/report.json',a.clients)
        for file in clients['artifacts']:
            path=Path(file)
            if path.suffix in ('.cpp','.log'):add(z,'clients/'+path.name,path)
        for label,file in [('functional',a.functional),('irq',a.irq)]:
            add(z,label+'/report.json',file)
            report=read(file)
            artifacts=report.get('artifacts',{})
            for command in report['commands']:
                path=Path(command['log']);add(z,label+'/logs/'+path.name,path)
                if 'stateSha256' in command:
                    path=path.with_name(command['name']+'-state.json');add(z,label+'/states/'+path.name,path)
            for item in artifacts:
                path=Path(item)
                if path.suffix=='.ram':blob(z,label+'/ram/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
                elif path.suffix=='.json':add(z,label+'/states/'+path.name,path)
        add(z,'irq-client/report.json',a.candidate)
        for file in candidate['artifacts']:
            path=Path(file)
            if path.suffix in ('.cpp','.h','.hpp','.log'):add(z,'irq-client/'+path.name,path)
        for label in extras:
            report=extras[label];file=getattr(a,label.replace('-','_'));add(z,label+'/report.json',file)
            for command in report.get('commands',[]):
                path=Path(command['log']);add(z,label+'/logs/'+path.name,path)
                if 'stateSha256' in command:
                    path=path.with_name(command['name']+'-state.json');add(z,label+'/states/'+path.name,path)
            if 'log' in report:add(z,label+'/logs/'+Path(report['log']).name,report['log'])
        control_path=Path(next(file for file in extras['counter-control']['inputs'] if 'counter-control-build-' in file and file.endswith('report.json')))
        control=read(control_path);assert control['passed'] and control['negativeOnly'] and control['rebuiltClientUnits']==1
        for group in ('inputs','protected','artifacts'):
            for file,digest in control[group].items():assert sha(file)==digest,file
        add(z,'counter-control-build/report.json',control_path)
        for file in control['artifacts']:
            path=Path(file)
            if path.suffix in ('.cpp','.log','.h','.hpp','.inc'):add(z,'counter-control-build/'+path.name,path)
        for earlier in ('irq-functional-v2','irq-campaign-v1','startup-v1','startup-v3','startup-v4'):
            folder=root/earlier
            for file in folder.glob('*.json'):add(z,'earlier/'+earlier+'/'+file.name,file)
            for file in folder.glob('*.log'):add(z,'earlier/'+earlier+'/'+file.name,file)
        for earlier in ('irq-candidate-v3','irq-candidate-v4','irq-counter-ablation-v1'):
            folder=root/earlier
            for file in folder.iterdir():
                if file.suffix in ('.json','.log','.cpp','.h','.hpp'):add(z,'earlier/'+earlier+'/'+file.name,file)
        frozen=root/'source-receipts/build_irq_live_experiment-counter-v4.py'
        old=read(root/'irq-candidate-v4/report.json');original=str(Path(__file__).with_name('build_irq_live_experiment.py').resolve())
        assert sha(frozen)==old['inputs'][original]
        add(z,'earlier/build_irq_live_experiment-counter-v4.py',frozen)
        for name in ('live_block.h','live_memory.h','live_memory.inc','live_instance.inc','live_engine.inc','live_prefix.inc','live_frontier.hpp',
                     'prepare_live_block.py','build_current_checkpoint_clients.py','test_live_block.py','test_live_persistent.py','test_live_final.py',
                     'build_irq_live_experiment.py','test_irq_live_experiment.py','prepare_live_profile.py','publish_live_block.py',
                     'test_live_startup.py','test_irq_live_account.py','build_live_counter_control.py','test_live_counter_control.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        blob(z,'verification.json',(json.dumps(evidence,indent=2)+'\n').encode())
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive),statistics=recomputed)))


if __name__=='__main__':main()
