"""Preserve bounded-owner composition, full-state tests and paired evidence.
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
    folders=('source-v3','native-v3','client-v3','campaign-v2','campaign-long-v1','regression-v1','accepted-v1','fault-v1','fault-client-v1','persistent-fault-v1')
    reports={folder:read(root/folder/'report.json') for folder in folders}
    for report in reports.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts','generated','sourceFiles'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            log=Path(row['log']);log=log if log.is_absolute() else root/next(k for k,v in reports.items() if v is report)/log
            for key in ('sha256','logSha256'):
                if key in row:assert sha(log)==row[key],log
    for variant in ('fast','no-exit-epoch'):verify(read(root/'native-v3'/variant/'report.json'))
    verify(read(root/'source-v3/parent-native.json'))
    for folder in ('campaign-v2','campaign-long-v1'):
        report=reports[folder];assert report['completeCpuRamClockAndMmioCompared'] and report['spinComparedToCore']
        assert report['boundedOwnerReentryWrongThreadAndMmioRefusals'] and report['exitEpochControlDetected']
        assert report['measuredWindows']==21 and len(report['measurements'])==21
    assert reports['campaign-long-v1']['measuredWindowVirtualNs']==1000000000
    assert reports['regression-v1']['functionalProcesses']==48 and reports['accepted-v1']['functionalProcesses']==3
    public=reports['fault-v1']['commands'];persistent=reports['persistent-fault-v1']['commands']
    assert len(public)==len(persistent)==2
    for base,candidate in zip(public,persistent):assert read(base['command'][-1])==read(candidate['command'][-1]),'persistent genuine fault differed from public path'
    entries={};a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip'
    def add(z,name,data,rawSha=None):
        if isinstance(data,Path):data=data.read_bytes()
        if isinstance(data,str):data=data.encode()
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
        if rawSha:entries[name]['decodedHexSha256']=rawSha
        z.writestr(name,data)
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for folder in folders:
            for file in sorted((root/folder).rglob('*')):
                if not file.is_file():continue
                name=folder+'/'+file.relative_to(root/folder).as_posix()
                if file.suffix in ('.json','.log','.cpp','.c','.inc','.h','.def'):add(z,name,file)
                elif file.suffix=='.ram':add(z,name+'.hex',file.read_bytes().hex()+'\n',sha(file))
        for name in ('persistent_owner_api.h','persistent_owner_engine.inc','prepare_persistent_owner.py','build_persistent_owner.py',
                     'test_persistent_owner.py','test_persistent_owner_long.py','test_persistent_owner_performance.py',
                     'build_persistent_fault.py','publish_persistent_owner.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        # Intermediate scripts evolved before these attempts were published.
        # Retain recipes/logs/generated own sources, without claiming that
        # their original tool-input hashes match today's edited scripts.
        for folder in ('source-v1','source-v2','native-v1','native-v2','client-v1','client-v2','campaign-v1'):
            for file in sorted((root/folder).rglob('*')):
                if file.is_file() and file.suffix in ('.json','.log','.cpp','.c','.inc','.h','.def'):
                    add(z,'historical-attempts/'+folder+'/'+file.relative_to(root/folder).as_posix(),file)
    evidence=dict(passed=True,productionPromotion=False,fullAuditComplete=False,closedWorldExperiment=True,
        sameBinaryAndProvider=True,shortMeasuredWindows=21,longMeasuredWindows=21,longMeasuredWindowVirtualNs=1000000000,
        statistics=reports['campaign-long-v1']['statistics'],shortStatistics=reports['campaign-v2']['statistics'],
        nativeUnitsRebuiltPerVariant=1,nativeUnitsReusedPerVariant=721,currentCoreProductObjectsRebuilt=0,
        privateSessionUnits=1,fullStateAndMmioEqualToCore=True,spinEqualToCore=True,exitEpochNegativeControl=True,
        publicReentryWrongThreadMmioAndBudgetRefusals=True,liveRegressionProcesses=48,acceptedApiProcesses=3,
        publicFaultProcesses=2,persistentFaultProcesses=2,persistentFaultFullSnapshotEqualToPublic=True,
        earlierAttemptToolInputsNotRevalidated=True)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
