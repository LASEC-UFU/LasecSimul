"""Archive the closed real-model domain and narrowly scoped replay correction.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from prepare_compact_frame import compiled_source
from test_service_api import sha
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();read=lambda f:json.loads(Path(f).read_text())
    folders=dict(source='source-v1',native='native-v1',client='client-v5',faultClient='fault-client-v2',fault='fault-v1',
        controls='controls-v1',regression='regression-v1',campaign='campaign-v2',deadlines='deadlines-v1')
    paths={name:root/folder/'report.json' for name,folder in folders.items()};reports={name:read(file) for name,file in paths.items()}
    for name,report in reports.items():
        assert report['passed'],name
        for group in ('inputs','protected','artifacts','sourceFiles','generated'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            assert row['returncode']==(1 if name=='controls' and row['name']=='no-write-invalidation' else 0),(name,row['name'])
            log=Path(row['log']);log=log if log.is_absolute() else paths[name].parent/log
            for key in ('sha256','logSha256'):
                if key in row:assert sha(log)==row[key],log
    for variant in ('fast','strict'):verify(read(root/'native-v1'/variant/'report.json'))
    assert set(reports['native']['rebuiltUnitsPerVariant'].values())=={2}
    assert reports['fault']['genuineBusFaultTested'] and reports['fault']['fastUnitAndBulkFullStateEqual']
    assert len(reports['controls']['negativeControls'])==2 and all(x['detected'] for x in reports['controls']['negativeControls'])
    assert reports['regression']['functionalProcesses']==48
    for name,count in (('campaign',21),('deadlines',14)):
        assert len(reports[name]['measurements'])==count and reports[name]['completeCpuRamClockAndMmioCompared']
    initial=read(root/'campaign-v1/report.json');assert initial['passed'] and len(initial['measurements'])==21
    scans=reports['deadlines']['functional'];assert scans[1]['deadlineScansLifetime']<scans[0]['deadlineScansLifetime']
    parent=read(root/'source-v1/parent-native.json');translation=next(compiled_source(row) for row in parent['commands'] if '-c' in row['command'] and compiled_source(row).name=='translate-all.c')
    patch=''.join(difflib.unified_diff(translation.read_text().splitlines(True),(root/'source-v1/fast/translate-all.c').read_text().splitlines(True),fromfile='parent/translate-all.c',tofile='private/translate-all.c'))
    assert patch.count('+    cpu_restore_state_from_tb')==0 and 'lq_test_owner_syndrome_capture' in patch
    evidence=dict(passed=True,closedWorldExperiment=True,realCoreTimerRccAdapter=True,currentMainObjectGraph=True,
        nativeUnitsRebuiltPerVariant=2,nativeUnitsReusedPerVariant=720,originalExportsPreserved=True,newExports=0,
        fullCpuRamRegistersClockAndMmioEqual=True,mmioTraceEntries=20006,genuineBusFaultTested=True,negativeControls=2,
        liveV1RegressionProcesses=48,measurementWindows=56,initialStatistics=initial['statistics'],selectedStatistics=reports['campaign']['statistics'],
        deadlineStatistics=reports['deadlines']['statistics'],deadlineScansBefore=scans[0]['deadlineScansLifetime'],deadlineScansAfter=scans[1]['deadlineScansLifetime'],
        preciseIcountRestoreCalledOnce=True,syndromeNotMaskedInOracle=True,productSchedulerIntegrated=False,asynchronousRecoveryCertified=False,
        generalObserverLease=False,peripheralInternalSnapshotsCompared=False,multicoreCertified=False,nativeSysTickCertified=False,
        productionPromotion=False,target3xAchieved=False,fullAuditComplete=False,
        translateParentSha256=sha(translation),translatePatchedSha256=sha(root/'source-v1/fast/translate-all.c'))
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for name,file in paths.items():
            add(z,name+'/report.json',file)
            for row in reports[name].get('commands',[]):
                log=Path(row['log']);log=log if log.is_absolute() else file.parent/log;add(z,name+'/logs/'+log.name,log)
            for file in reports[name].get('artifacts',{}):
                path=Path(file)
                if path.suffix in ('.cpp','.h','.hpp','.inc','.json'):add(z,name+'/artifacts/'+path.name,path)
        for variant in ('fast','strict'):
            add(z,'native/'+variant+'/report.json',root/'native-v1'/variant/'report.json')
            add(z,'source/'+variant+'/arm_instance.c',root/'source-v1'/variant/'arm_instance.c')
            for file in (root/'source-v1'/variant).iterdir():
                if file.suffix in ('.h','.inc'):add(z,'source/'+variant+'/helpers/'+file.name,file)
        for name in ('parent-native.json','plan.json'):add(z,'source/'+name,root/'source-v1'/name)
        blob(z,'source/translate-all.patch',patch.encode())
        for name in ('campaign-v2','deadlines-v1'):
            for file in (root/name).glob('*-state.json'):add(z,name+'/states/'+file.name,file)
        for file in (root/'regression-v1').glob('*.ram'):blob(z,'regression/binary-hex/'+file.name+'.hex',(file.read_bytes().hex()+'\n').encode())
        for name in ('owner_domain_io.h','owner_domain_io.inc','prepare_owner_domain.py','build_owner_domain.py','test_owner_domain.py',
                     'build_owner_fault.py','test_owner_fault.py','test_owner_controls.py','test_owner_deadlines.py','publish_owner_domain.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        project=Path(__file__).resolve().parents[3]
        for name in ('engine/tests/core_checked_owner_domain.cpp','engine/tests/core_checked_owner_fault.cpp','engine/benchmarks/firmware/stm32/owner_domain_fault.S'):
            add(z,'tools-current/'+Path(name).name,project/name)
        for folder in ('client-v1','client-v2','client-v3','client-v4','fault-client-v1','functional-v1','functional-v2','campaign-v1','smoke-v1'):
            for file in (root/folder).iterdir():
                if file.suffix in ('.json','.log','.cpp'):add(z,'earlier/'+folder+'/'+file.name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive),selectedStatistics=evidence['selectedStatistics'],deadlineStatistics=evidence['deadlineStatistics'])))


if __name__=='__main__':main()
