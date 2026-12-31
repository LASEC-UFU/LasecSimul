"""Verify boundary/minimum-span experiments; archive QEMU changes as a patch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha
from test_context_retirement import verify
from prepare_compact_frame import compiled_source

ROOT=Path(__file__).resolve().parents[3]


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    folders=dict(source='source-v9',native='native-v9',template='candidate-v3',driver='candidate-v4',minimum='minimum-4-v1',baseline='baseline-v2',
        selected='minimum-4-campaign-v1',short='full-campaign-v1',direct='minimum-direct-v1',cache='cache-direct-v1',recovery='recovery-v2',clients='clients-v1',regression='regression-v1')
    paths={name:root/folder/'report.json' for name,folder in folders.items()};reports={name:read(file) for name,file in paths.items()}
    for name,report in reports.items():
        assert report['passed'],name
        for group in ('inputs','protected','artifacts','generated','sourceFiles'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            log=Path(row['log']);log=log if log.is_absolute() else paths[name].parent/log;assert row['returncode']==0,(name,row['name'])
            if 'sha256' in row:assert sha(log)==row['sha256']
            if 'logSha256' in row:assert sha(log)==row['logSha256']
    for variant in ('fast','uncached','cache-only','strict','corrupt-origin'):verify(read(root/'native-v9'/variant/'report.json'))
    assert all(x==3 for x in reports['native']['rebuiltUnitsPerVariant'].values())
    assert reports['minimum']['minimumFutureUnits']==4 and reports['minimum']['componentUnitsRebuilt']==2
    assert reports['driver']['driverUnitsRebuilt']==1 and reports['driver']['privateClientUnitsReused']==4
    for name in ('selected','short','direct','cache'):
        campaign=reports[name];assert len(campaign['measurements'])==(12 if name=='cache' else 28)
        for row in campaign['functional']:
            states=[read(x['command'][-1]) for x in (row['reference'],row['candidate'])];assert states[0]==states[1]
            for state in states:
                for phase in ('warmCpu','endCpu'):
                    assert state[phase]['fullSnapshotAvailable']==(row['backend']=='exclusive')
                    if row['backend']=='exclusive':assert len(state[phase]['fullSnapshotHex'])>576
            traces=[[x for x in Path(data['log']).read_text().splitlines() if x.startswith('irqMmio=')] for data in (row['reference'],row['candidate'])]
            assert traces[0] and traces[0]==traces[1]
    def blocks(name):
        row=next(x for x in reports[name]['functional'] if x['backend']=='exclusive')['candidate'];return row['live']
    selected,short=blocks('selected'),blocks('short')
    assert selected['accepted']==19999 and short['accepted']==40000 and selected['opened']<short['opened']
    recovery=reports['recovery'];assert recovery['recoveryInsideIrqEntryPrefix'] and recovery['materializedCycles']==1
    assert len(recovery['functional'])==1 and len(recovery['negativeControls'])==1 and recovery['negativeControls'][0]['detected']
    fastState=recovery['functional'][0];assert sha(fastState['stateFile'])==fastState['stateSha256'] and fastState['fullStateAndTraceEqual']
    badState=recovery['negativeControls'][0];assert sha(badState['stateFile'])==badState['stateSha256']
    regression=reports['regression'];assert regression['functionalProcesses']==48 and len(regression['commands'])==48
    for row in regression['functional']:
        left,right=row['baseline'],row['candidate'];assert left['state']==right['state']
        assert read(left['stateFile'])==left['state'] and read(right['stateFile'])==right['state']
        assert Path(left['ramFile']).read_bytes()==Path(right['ramFile']).read_bytes()
    for name in ('irq_boundary.h','irq_boundary.inc','irq_boundary_memory.inc'):
        assert sha(Path(__file__).with_name(name))==sha(root/'source-v9/fast'/name)
    parent=read(root/'source-v9/parent-native.json')
    tlb=next(compiled_source(x) for x in parent['commands'] if '-c' in x['command'] and compiled_source(x).name=='cputlb.c')
    patched=root/'source-v9/fast/cputlb.c'
    patch=''.join(difflib.unified_diff(tlb.read_text().splitlines(True),patched.read_text().splitlines(True),fromfile='parent/cputlb.c',tofile='private/cputlb.c'))
    assert 'lq_test_checkpoint_before_recompile' in patch and 'lq_test_checkpoint_mmio_boundary' in patch
    evidence=dict(passed=True,privateExperiment=True,acceptedBlocksBefore=short['accepted'],acceptedBlocksAfter=selected['accepted'],
        openedBefore=short['opened'],openedAfter=selected['opened'],minimumFutureUnits=4,virtualWindowIncludingWarmupNs=200000000,
        selectedStatistics=reports['selected']['statistics'],shortBlockStatistics=reports['short']['statistics'],
        directStatistics=reports['direct']['statistics'],contextCacheStatistics=reports['cache']['statistics'],
        measurementWindows=96,functionalComparisonProcesses=16,irqRecoveryProcesses=1,originNegativeControls=1,liveV1RegressionProcesses=48,
        currentMainRegressionClients=True,regressionClientUnitsRebuilt=1,regressionClientUnitsReused=4,
        fullExclusiveCpuSnapshotCompared=True,serviceCpuSnapshotSupported=False,ramRegistersClockAndMmioCompared=True,
        contextValidatedBeforeTransaction=True,originSeparateFromBoundary=True,syndromePreservedBeforeIoRecompile=True,
        originalExportsAndOrdinalsPreserved=True,nativeUnitsRebuiltPerVariant=3,nativeUnitsReusedPerVariant=719,
        noNativeProductionPromotion=True,noCoreProductSourcesChanged=True,coreGraphIncludesPendingSharedMemory=True,
        generalObserverLease=False,multicoreCertified=False,target3xAchieved=False,fullAuditComplete=False,
        cputlbParentSha256=sha(tlb),cputlbPatchedSha256=sha(patched))
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for name,file in paths.items():
            add(z,name+'/report.json',file);report=reports[name]
            for row in report.get('commands',[]):
                log=Path(row['log']);log=log if log.is_absolute() else file.parent/log;add(z,name+'/logs/'+log.name,log)
            for file in report.get('artifacts',{}):
                path=Path(file)
                if path.suffix in ('.cpp','.h','.hpp','.inc','.json'):add(z,name+'/artifacts/'+path.name,path)
        add(z,'source/plan.json',root/'source-v9/plan.json');add(z,'source/parent-native.json',root/'source-v9/parent-native.json')
        blob(z,'source/cputlb.patch',patch.encode())
        for file in (root/'source-v9/fast').iterdir():
            if file.suffix in ('.h','.inc'):add(z,'source/helpers/'+file.name,file)
        for variant in ('fast','uncached','cache-only','strict','corrupt-origin'):
            add(z,'native/'+variant+'/report.json',root/'native-v9'/variant/'report.json')
            for name in ('arm_instance.c','arm_map.c'):add(z,'source/'+variant+'/'+name,root/'source-v9'/variant/name)
        for name in ('selected','short','direct','cache','recovery'):
            for file in paths[name].parent.glob('*-state.json'):add(z,name+'/states/'+file.name,file)
        for file in paths['regression'].parent.glob('*.ram'):blob(z,'regression/binary-hex/'+file.name+'.hex',(file.read_bytes().hex()+'\n').encode())
        for name in ('irq_boundary.h','irq_boundary.inc','irq_boundary_memory.inc','prepare_irq_boundary.py','build_managed_boundary_probe.py',
                     'build_managed_boundary_ablation.py','build_boundary_catchup.py','build_boundary_minimum.py','test_boundary_comparison.py','test_irq_boundary_recovery.py','test_irq_boundary_regression.py','publish_irq_boundary.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        for number in range(1,9):
            source=root/f'source-v{number}'
            for name in ('report.json','fast/irq_boundary.inc','fast/irq_boundary.h','fast/irq_boundary_memory.inc'):
                file=source/name
                if file.is_file():add(z,f'earlier/source-v{number}/'+name,file)
        for folder in ('candidate-v1','candidate-v2','functional-v1','functional-v2','campaign-v1','campaign-v2','native-v6'):
            for file in (root/folder).glob('*.log'):add(z,'earlier/'+folder+'/'+file.name,file)
            for name in ('commands.json','report.json'):
                file=root/folder/name
                if file.is_file():add(z,'earlier/'+folder+'/'+name,file)
        for file in (root/'campaign-v2').glob('*-state.json'):add(z,'earlier/campaign-v2/states/'+file.name,file)
        for file in root.glob('smoke-*.log'):add(z,'earlier/'+file.name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive),directStatistics=evidence['directStatistics'])))


if __name__=='__main__':main()
