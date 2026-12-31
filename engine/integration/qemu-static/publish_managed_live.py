"""Archive the private managed-runtime composition and its measured limits.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]
def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','main','native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve()
    paths={name:root/folder/'report.json' for name,folder in
           (('candidate','candidate-v3'),('baseline','baseline-v2'),('campaign','campaign-v2'),('control','control-v1'),('late','late-v3'))}
    reports={name:read(file) for name,file in paths.items()}
    main=read(a.main);assert main['passed'] and main['productionMain'] and not main['cleanBuild']
    for report in (*reports.values(),main):
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    for variant in ('fast','skip-replay'):verify(read(a.native.parent/variant/'report.json'))
    candidate=reports['candidate'];campaign=reports['campaign'];late=reports['late']
    assert candidate['managedLiveFixture'] and candidate['livePrefixExperiment'] and not reports['baseline']['livePrefixExperiment']
    assert len(campaign['functional'])==2 and len(campaign['measurements'])==28
    assert len(late['functional'])==2 and len(late['negativeControls'])==1 and late['negativeControls'][0]['detected']
    for report in reports.values():
        for row in report['commands']:
            log=Path(row['log']);log=log if log.is_absolute() else paths[next(k for k,v in reports.items() if v is report)].parent/log
            if 'sha256' in row:assert sha(log)==row['sha256']
            if 'logSha256' in row:assert sha(log)==row['logSha256']
    for group in campaign['functional']:
        states=[read(row['command'][-1]) for row in (group['reference'],group['candidate'])]
        assert states[0]==states[1]
        traces=[[x for x in Path(row['log']).read_text().splitlines() if x.startswith('irqMmio=')] for row in (group['reference'],group['candidate'])]
        assert traces[0] and traces[0]==traces[1]
    for row in late['functional']:assert sha(row['stateFile'])==row['stateSha256'] and row['ramRegistersClockAndMmioEqual']
    evidence=dict(passed=True,privateManagedCheckedRuntime=True,productionMainGraph=True,developmentCacheUsed=True,cleanBuild=False,
        managedMemoryCopiedOnOwner=True,controllerUsesAcceptedPlane=True,cpuUsesPrivatePlane=True,versionedIrqRoute=True,
        acceptedWriteSyncRoute=True,automaticPreEventRecovery=True,lateZeroAndPositivePrefix=True,missingReplayDetected=True,
        sameProviderManagedBaseline=True,fullRam17RegistersClockAndMmioEqual=True,functionalCampaignProcesses=4,
        lateFunctionalProcesses=2,lateNegativeControls=1,throughputWindows=28,statistics=campaign['statistics'],
        productionPromotion=False,actualDmaControllerCertified=False,multicoreCertified=False,solverAccessLease=False,
        asynchronousProducerLease=False,serviceLiveExecutorEnabled=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True,nativeRebuilt=False)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'main/report.json',a.main);add(z,'native/report.json',a.native)
        for variant in ('fast','skip-replay'):add(z,'native/'+variant+'/report.json',a.native.parent/variant/'report.json')
        for name,file in paths.items():
            add(z,name+'/report.json',file);report=reports[name]
            for row in report['commands']:
                log=Path(row['log']);log=log if log.is_absolute() else file.parent/log
                add(z,name+'/logs/'+log.name,log)
            for source in report.get('artifacts',{}):
                path=Path(source)
                if path.suffix in ('.cpp','.h','.hpp','.inc','.json'):add(z,name+'/artifacts/'+path.name,path)
        for file in (root/'campaign-v2').glob('*-state.json'):add(z,'campaign/states/'+file.name,file)
        for file in (root/'late-v3').glob('*-state.json'):add(z,'late/states/'+file.name,file)
        for name in ('build_irq_managed_live.py','managed_live_frontier.hpp','live_frontier.hpp','build_managed_live_control.py','test_managed_live_late.py','publish_managed_live.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        # Earlier observations remain historical; do not assert their changed
        # builder paths still describe the current source.
        for folder in ('candidate-v1','candidate-v2','baseline-v1','campaign-v1','late-v1','late-v2'):
            for pattern in ('report.json','commands.json','*.log'):
                for file in (root/folder).glob(pattern):add(z,'earlier/'+folder+'/'+file.name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),statistics=campaign['statistics'],archiveSha256=sha(archive))))


if __name__=='__main__':main()
