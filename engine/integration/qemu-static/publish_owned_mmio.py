"""Archive the combined provider, exact oracles and owned MMIO controls.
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
    folders=dict(source='source-v3',native='native-v2',client='client-v1',functional='functional-v1',controls='controls-v2',
        direct='direct-v1',campaign='campaign-v1',fault='fault-v1',regression='regression-v1',accepted='accepted-v1')
    paths={name:root/folder/'report.json' for name,folder in folders.items()};reports={name:read(file) for name,file in paths.items()}
    for name,report in reports.items():
        assert report['passed'],name
        for group in ('inputs','protected','artifacts','sourceFiles','generated'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
        for row in report.get('commands',[]):
            assert row['returncode']==row.get('expected',0),(name,row['name'])
            log=Path(row['log']);log=log if log.is_absolute() else paths[name].parent/log
            for key in ('sha256','logSha256'):
                if key in row:assert sha(log)==row[key],log
    for variant in ('fast','no-irq','no-limit'):verify(read(root/'native-v2'/variant/'report.json'))
    assert set(reports['native']['rebuiltUnitsPerVariant'].values())=={2}
    assert len(reports['direct']['measurements'])==14 and len(reports['campaign']['measurements'])==21
    assert reports['controls']['spinCompleteStateAndMmioEqual'] and len(reports['controls']['negativeControls'])==2
    assert reports['fault']['fastUnitAndBulkFullStateEqual'] and reports['regression']['functionalProcesses']==48
    assert reports['accepted']['combinedProviderRetainsApi208'] and len(reports['accepted']['functional'])==3
    assert all(row['counts']['rejected']==0 for row in reports['accepted']['functional'])
    direct=reports['direct']['functional'];assert direct[0]['runs']==20000 and direct[1]['runs']==10000
    assert direct[0]['instructionsLifetime']==direct[1]['instructionsLifetime']==240007
    assert direct[0]['mmioLifetime']==direct[1]['mmioLifetime']==20006
    parent=read(root/'source-v3/parent-native.json');translation=next(compiled_source(row) for row in parent['commands'] if '-c' in row['command'] and compiled_source(row).name=='translate-all.c')
    patch=''.join(difflib.unified_diff(translation.read_text().splitlines(True),(root/'source-v3/fast/translate-all.c').read_text().splitlines(True),fromfile='parent/translate-all.c',tofile='private/translate-all.c'))
    assert 'owner_syndrome' in patch and patch.count('+    cpu_restore_state_from_tb')==0
    evidence=dict(passed=True,closedWorldExperiment=True,realCoreTimerRccAdapter=True,originalExportsPreserved=True,acceptedApi208Retained=True,privateExtraOrdinal=209,
        nativeUnitsRebuiltPerVariant=2,nativeUnitsReusedPerVariant=720,currentMainObjectGraph=True,newCoreClientUnits=1,
        measuredRunsBefore=20000,measuredRunsAfter=10000,measuredWindowNs=100000000,mmioLifetime=20006,instructionsLifetime=240007,
        fullCpuRamClockAndMmioEqual=True,spinUnitAnd1024BulkMatchCore=True,negativeControls=2,genuineBusFaultRevalidated=True,
        liveV1RegressionProcesses=48,acceptedStateProcesses=3,measurementWindows=35,directStatistics=reports['direct']['statistics'],selectedStatistics=reports['campaign']['statistics'],
        ordinaryActiveReentryAllowed=False,modelOwnershipProvedByNativeGuards=False,productSchedulerIntegrated=False,
        asynchronousRecoveryCertified=False,peripheralInternalSnapshotsCompared=False,nativeSysTickCertified=False,multicoreCertified=False,
        productionPromotion=False,target3xAchieved=False,fullAuditComplete=False)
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
                if path.suffix in ('.cpp','.h','.hpp','.inc','.json','.S'):add(z,name+'/artifacts/'+path.name,path)
        for variant in ('fast','no-irq','no-limit'):
            add(z,'native/'+variant+'/report.json',root/'native-v2'/variant/'report.json')
            add(z,'source/'+variant+'/arm_instance.c',root/'source-v3'/variant/'arm_instance.c')
            for file in (root/'source-v3'/variant).iterdir():
                if file.suffix in ('.h','.inc'):add(z,'source/'+variant+'/helpers/'+file.name,file)
        for name in ('parent-native.json','plan.json'):add(z,'source/'+name,root/'source-v3'/name)
        blob(z,'source/translate-all.patch',patch.encode())
        for name in ('functional-v1','direct-v1','campaign-v1','controls-v2'):
            for file in (root/name).glob('*-state.json'):add(z,name+'/states/'+file.name,file)
        for file in (root/'regression-v1').glob('*.ram'):blob(z,'regression/binary-hex/'+file.name+'.hex',(file.read_bytes().hex()+'\n').encode())
        for name in ('owned_mmio_api.h','owned_mmio_instance.inc','prepare_owned_mmio.py','build_owned_mmio.py','test_owned_mmio.py',
                     'test_owned_mmio_performance.py','test_owned_mmio_fault.py','test_owned_mmio_accepted.py','publish_owned_mmio.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for folder in ('controls-v1','native-v1'):
            for file in (root/folder).glob('*'):
                if file.is_file() and file.suffix in ('.json','.log'):add(z,'earlier/'+folder+'/'+file.name,file)
        for number in (1,2):
            for name in ('report.json','plan.json'):
                file=root/('source-v'+str(number))/name
                if file.is_file():add(z,'earlier/source-v'+str(number)+'/'+name,file)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive),directStatistics=evidence['directStatistics'],selectedStatistics=evidence['selectedStatistics'])))


if __name__=='__main__':main()
