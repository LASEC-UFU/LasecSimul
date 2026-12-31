"""Verify the production Scheduler event handoff and automatic TCG recovery.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from publish_live_ingress import trace_check
from test_context_retirement import verify


def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))
ROOT=Path(__file__).resolve().parents[3]


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve()
    paths={name:root/folder/'report.json' for name,folder in [('main','main-v3'),('unit','gcc-unit-v2'),('ctest','ctest-v1'),('clients','clients-v1'),('campaign','campaign-v1'),('control','native-control-v2')]}
    reports={name:read(file) for name,file in paths.items()};native=read(a.native);verify(read(a.native.parent/'fast/report.json'))
    for report in reports.values():
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    assert reports['main']['productionMain'] and not reports['main']['cleanBuild'] and reports['main']['compilerJobs']==1
    assert reports['unit']['scenarios']==4 and reports['unit']['negativeControls']==1 and reports['ctest']['tests']==7 and reports['ctest']['mainArtifactsUnchanged']
    assert reports['campaign']['functionalProcesses']==72 and len(reports['campaign']['commands'])==74 and len(reports['campaign']['negativeControls'])==2
    assert all(row['detected'] for row in reports['campaign']['negativeControls'])
    assert reports['control']['negativeDetected'] and reports['control']['automaticHandoffRequired'] and reports['control']['privateSchedulerUnitsRebuilt']==1
    for name,report in reports.items():
        for row in report['commands']:
            log=Path(row['log']);log=log if log.is_absolute() else paths[name].parent/log
            assert row['returncode']==row.get('expected',0)
            if 'sha256' in row:assert sha(log)==row['sha256']
            if 'logSha256' in row:assert sha(log)==row['logSha256']
    for row in reports['campaign']['functional']:
        baseline=row['baseline'];candidate=row['candidate'];assert baseline['state']==candidate['state']
        for data in (baseline,candidate):
            assert read(data['stateFile'])==data['state'] and sha(data['trace'])==data['traceSha256'];trace_check(data['trace'],data['state'])
        assert Path(baseline['trace']).read_bytes()==Path(candidate['trace']).read_bytes()
    evidence=dict(passed=True,productionSchedulerHook=True,productionMainRebuilt=True,developmentCacheUsed=True,cleanBuild=False,
        gccUnitScenarios=4,gccNegativeControls=1,productionCTests=7,automaticNativeFunctionalProcesses=72,nativeNegativeControls=3,
        callbackOutsideCoreMutex=True,componentOnlyEventsCovered=True,quietObserversCovered=True,failedPreparationPreventsAction=True,
        independentNativeControlDetected=True,fullRamRegistersClockSnapshotTraceCompared=True,inputDomainRequiresOtherInput=True,
        nativeProviderRebuilt=False,newClientUnits=2,reusedClientUnits=len(reports['clients']['reusedClientUnits']),
        managedRuntimeRegistration=False,solverAccessLease=False,asynchronousProducerLease=False,automaticRetryOfFailedEvent=False,
        throughputMeasured=False,target3xAchieved=False,fullAuditComplete=False,coreGraphIncludesPendingSharedMemory=True)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'native/report.json',a.native);add(z,'native/fast/report.json',a.native.parent/'fast/report.json')
        for name,file in paths.items():
            report=reports[name];add(z,name+'/report.json',file)
            for row in report['commands']:
                log=Path(row['log']);log=log if log.is_absolute() else file.parent/log;add(z,name+'/logs/'+log.name,log)
            for source in report.get('artifacts',{}):
                path=Path(source)
                if path.suffix in ('.trace',):blob(z,name+'/binary-hex/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
                elif path.suffix in ('.cpp','.h','.hpp','.inc','.json') and name!='main':add(z,name+'/artifacts/'+path.name,path)
        for name in ('core/CMakeLists.txt','core/src/simulation/Scheduler.hpp','core/src/simulation/Scheduler.cpp','core/test/core/simulation/SchedulerBeforeEventTest.cpp','engine/tests/core_checked_live_ingress.cpp'):
            add(z,'current/'+name,ROOT/name)
        for name in ('test_scheduler_before_event.py','test_scheduler_commit_main.py','test_live_auto_ingress.py','test_before_event_native_control.py','publish_before_event.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        for folder in ('main-v1','main-v2','gcc-unit-v1','native-control-v1'):
            for file in (root/folder).glob('*.log'):add(z,'earlier/'+folder+'/'+file.name,file)
            for file in (root/folder).glob('commands.json'):add(z,'earlier/'+folder+'/'+file.name,file)
        blob(z,'verification.json',(json.dumps(evidence,indent=2)+'\n').encode())
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
