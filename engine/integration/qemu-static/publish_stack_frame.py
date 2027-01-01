"""Archive basic-frame ablations, exact recipes and complete-state evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_service_api import sha
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    folders=('source-v5','native-v5','client-v3','campaign-v3','regression-v3')
    reports={folder:read(root/folder/'report.json') for folder in folders};protected={}
    for report in reports.values():
        assert report['passed']
        for group in ('artifacts','protected'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    for variant in ('fast','skip-mpu','skip-dirty','bulk-dirty'):verify(read(root/'native-v5'/variant/'report.json'))
    previousManifest=read(Path(__file__).parents[3]/'docs/auditoria/execucao/r10-frame-irq-v4/manifesto.json')
    previousArchive=Path(__file__).parents[3]/'docs/auditoria/execucao/r10-frame-irq-v4'/previousManifest['archive']
    assert sha(previousArchive)==previousManifest['archiveSha256']
    previousStats=previousManifest['statistics']
    nextCampaign=reports['campaign-v3'];assert nextCampaign['completeCpuRamClockAndMmioCompared'] and nextCampaign['frameCountersReconciled']
    assert nextCampaign['measuredWindows']==49 and len(nextCampaign['measurements'])==49 and nextCampaign['sameBinary']
    assert reports['regression-v3']['functionalProcesses']==48
    for row in nextCampaign['measurements']:
        stats=row['stackFrame']
        if row['mode'] in ('old','0'):assert stats['pushes']==stats['pops']==stats['ramWords']==0
        else:assert stats['fallbacks']==0 and stats['pushes']==stats['pops']==109999 and stats['ramWords']==1759984
    entries={};a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip'
    def add(z,name,data,decoded=None,binary=False):
        if isinstance(data,Path):data=data.read_bytes()
        if isinstance(data,str):data=data.encode()
        if not binary:data.decode('utf-8');assert b'\0' not in data,name
        assert name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
        if decoded:entries[name]['decodedSha256']=decoded
        z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for folder in folders:
            for file in sorted((root/folder).rglob('*')):
                if not file.is_file():continue
                name=folder+'/'+file.relative_to(root/folder).as_posix()
                if file.suffix in ('.json','.log','.cpp','.c','.h','.inc','.def'):add(z,name,file)
                elif file.suffix=='.ram':add(z,name,file.read_bytes().hex()+'\n',sha(file))
        for name in ('stack_frame_api.h','stack_frame.h','stack_frame_memory.inc','stack_frame_instance.inc','stack_frame_engine.inc',
                     'prepare_stack_frame.py','build_stack_frame.py','build_private_native.py',
                     'test_stack_frame_performance.py','test_live_block.py','test_irq_boundary_regression.py','publish_stack_frame.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        add(z,'prior-campaign/r10-frame-irq-v4-manifesto.json',Path(__file__).parents[3]/'docs/auditoria/execucao/r10-frame-irq-v4/manifesto.json')
        add(z,'prior-campaign/r10-frame-irq-v4-evidencias.zip',previousArchive,binary=True)
        for folder in ('source-v1','source-v2','native-v1','native-v2'):
            for file in sorted((root/folder).rglob('*')):
                if file.is_file() and file.suffix in ('.json','.log','.c','.h','.inc'):add(z,'attempts/'+folder+'/'+file.relative_to(root/folder).as_posix(),file)
    evidence=dict(passed=True,productionPromotion=False,fullAuditComplete=False,closedWorldExperiment=True,
        modes=['baseline persistent','fallback','permission reuse','physical cache','permission plus physical cache',
               'grouped dirty invalidation','grouped invalidation plus checkpoint guard reuse'],
        previousStatistics=previousStats,statistics=nextCampaign['statistics'],functionalFullStateProcesses=14,
        previousMeasuredWindows=42,measuredWindows=49,measuredWindowVirtualNs=1000000000,
        sameCandidateProviderAcrossModes=True,priorProviderBaselineCompared=True,liveRegressionProcesses=48,
        fullCpuRamClockMmioAndSpinEqualToCore=True,stackOpsPerMeasuredWindow=219998,stackWordsPerMeasuredWindow=1759984,
        mpuAndDirtyNegativeControlsNotExercised=True,nativeUnitsRebuiltPerVariant=3,nativeUnitsReusedPerVariant=719,
        onlyBasicNonsecureV7RamFrameCanUseFastPath=True,
        continuousCheckpointExclusionCheckedAtFrameEntry=True,
        checkpointBarrierRetainedWhenExclusionIsFalse=True,
        coreSchedulerIntegration=reports['regression-v3'].get('coreSchedulerIntegration',False),
        historicalReferenceSourcesAllowed=nextCampaign.get('historicalReferenceSourcesAllowed',False))
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
