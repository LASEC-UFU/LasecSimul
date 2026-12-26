"""Publish numeric CPU/common/DWT capture, closed recipe and full replay evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save
from run_checkpoint_cost import differences
from test_context_retirement import verify
from test_service_api import ROOT
from native_cpu_numeric_update import PROFILE_SHA256


def main():
    p=argparse.ArgumentParser(description=__doc__)
    names=('build','functional','performance','native','verification','replay','profile','bundle','bundle-controls','profile-controls','parent-profile-controls','output')
    for name in names:p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();paths={name:getattr(a,name) for name in ('build','functional','performance','native','verification','replay','bundle_controls','profile_controls','parent_profile_controls')}
    reports={name:json.loads(file.read_text(encoding='utf-8')) for name,file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    build,functional,performance,native,replay=(reports[name] for name in ('build','functional','performance','native','replay'))
    reference_file=next(Path(f) for f in functional['inputs'] if Path(f).parent.name=='functional-v2')
    assert sha(reference_file)==functional['inputs'][str(reference_file)]
    reference_functional=json.loads(reference_file.read_text())
    assert reference_functional['passed'] and reference_functional['functionalProcesses']==470
    paths['reference_functional']=reference_file;reports['reference_functional']=reference_functional
    assert functional['functionalProcesses']==470 and functional['negativeControls']==2
    assert functional['syntheticCpuProcesses']==146 and functional['syntheticCpuStatesPerProcess']==16
    assert performance['measuredWindows']==300 and performance['matchedTriples']==100
    assert native['sourceUnits']==722 and not native['nativeObjectReuse'] and replay['functionalProcesses']==232
    assert reports['verification']['nativeReportSha256']==sha(a.native)
    assert replay['inputs'][str(a.native.resolve())]==sha(a.native)
    assert native['ownedUpdate']['ownedUpdateSha256']==PROFILE_SHA256
    assert len(reports['bundle_controls']['controls'])==14 and reports['profile_controls']['negativeControls']==8 and reports['parent_profile_controls']['negativeControls']==6
    verify(native)
    for report in reports.values():
        for group in ('inputs','protected','artifacts','closures','generated','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    # Verify the performance state comparisons again, independent of ratios.
    cost_file=next(Path(file) for file in performance['inputs'] if file.endswith('cost-v1\\report.json') or file.endswith('cost-v1/report.json'))
    cost=json.loads(cost_file.read_text())
    for row in performance['windows']:
        expected=json.loads(Path(cost['references']['168000000-'+str(row['units'])]['file']).read_text())
        actual=json.loads(Path(row['state']).read_text());raw=Path(row['ram']).read_bytes()
        assert not differences(expected['state'],actual,bytes.fromhex(expected['ramSnapshotsHex']),raw),row['name']
    source=ROOT/'engine/cpu/tcg/arm_snapshot.c';numeric=source.with_name('arm_snapshot_numeric.inc')
    assert sha(numeric)==build['inputs'][str(numeric)]
    expanded=source.read_text().replace('#include "arm_snapshot_numeric.inc"',numeric.read_text().rstrip('\n'))
    measured=Path(build['providers']['fast']).with_name('arm_snapshot.c')
    assert expanded.encode('utf-8')==measured.read_bytes(),'product differs from measured candidate'
    profile=json.loads(a.profile.read_text());assert profile['version']==7 and sha(a.profile)==PROFILE_SHA256
    bundle=json.loads((a.bundle/'bundle.json').read_text());assert len(bundle['files'])==1732
    assert bundle['ownedUpdateSha256']==sha(a.profile)
    for file,digest in bundle['files'].items():assert sha(a.bundle/file)==digest,file
    payload={}
    def add(name,file,digest=None):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        if digest:assert hashlib.sha256(data).hexdigest()==digest,file
        payload[name]=data
    for name,file in paths.items():add('reports/'+name+'.json',file)
    receipt=a.native.parent.with_name(a.native.parent.name+'-bundle-execution.json')
    executed=json.loads(receipt.read_text())
    assert executed['passed'] and executed['pythonBytecodeDisabled']
    assert executed['reportSha256']==sha(a.native) and executed['bundleManifestSha256']==sha(a.bundle/'bundle.json')
    add('rebuild/bundle-execution.json',receipt)
    configuration=a.native.parent/'configuration-report.json'
    configured=json.loads(configuration.read_text());assert configured['passed'] and configured['archiveSdkFilesVerified']==17970
    add('rebuild/configuration-report.json',configuration)
    add('rebuild/configuration.log',a.native.parent/'configuration.log')
    add('bundle/bundle.json',a.bundle/'bundle.json');add('bundle/bundle.sha256',a.bundle/'bundle.sha256')
    for file in a.profile.parent.rglob('*'):
        if file.is_file():add('profile/'+file.relative_to(a.profile.parent).as_posix(),file)
    ram_evidence={}
    for key in ('functional','performance','replay','reference_functional'):
        report=reports[key]
        for row in report['commands']:
            if row['name'].startswith('compile-'):continue
            file=Path(row['log']);add(key+'/logs/'+file.name,file,report['artifacts'][str(file)])
        for file,digest in report['artifacts'].items():
            path=Path(file)
            if path.suffix=='.json':add(key+'/states/'+path.name,path,digest)
            if path.suffix=='.ram':
                raw=path.read_bytes();assert hashlib.sha256(raw).hexdigest()==digest
                assert len(raw) in (131072,262144)
                name='ram/'+digest+'.hex'
                if digest not in ram_evidence:
                    assert name not in payload;payload[name]=(raw.hex()+'\n').encode('ascii')
                    ram_evidence[digest]=dict(entry=name,bytes=len(raw))
    for file in cost['references'].values():add('reference/'+Path(file['file']).name,file['file'],file['sha256'])
    for label in ('bundle_controls','profile_controls','parent_profile_controls'):
        report=reports[label]
        for row in report.get('commands',[]):
            file=Path(row['log']);file=file if file.is_absolute() else paths[label].parent/file
            add(label+'/'+file.name,file,row.get('logSha256'))
    project_files={ROOT/'engine/cpu/tcg'/name for name in ('arm_snapshot.c','arm_snapshot_numeric.inc','arm_snapshot_internal.h','arm_checkpoint.inc')}
    project_files.update(ROOT/'engine/integration/qemu-static'/name for name in (
        'probe_cpu_numeric_snapshot.py','test_cpu_numeric_snapshot.py','measure_nvic_snapshot.py','native_cpu_numeric_update.py',
        'native_nvic_snapshot_update.py',
        'build_single_capture.py','native_single_capture_update.py',
        'native_owned_update.py','native_owned_bundle.py','test_native_owned_bundle.py','test_native_cpu_numeric_update.py','test_native_nvic_snapshot_update.py',
        'test_native_checkpoint_update.py','verify_native_owned_build.py','test_rebuilt_nvic_snapshot.py','publish_cpu_numeric_snapshot.py',
        'verify_nvic_evidence.py','test_nvic_evidence.py','run_checkpoint_cost.py'))
    for file in project_files:add('source/'+file.relative_to(ROOT).as_posix(),file)
    # Diagnostic variants contain only own project code, never SDK bodies.
    for file,digest in build['generated'].items():
        path=Path(file)
        if path.suffix in ('.c','.h','.inc'):add('private-source/'+path.resolve().relative_to(a.build.parent.resolve()).as_posix(),path,digest)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as output:
        for name,data in sorted(payload.items()):output.writestr(name,data)
    with ZipFile(archive) as check:
        assert not check.testzip()
        for name,data in payload.items():assert check.read(name)==data
    save(a.output/'manifesto.json',dict(passed=True,functionalProcesses=470,negativeWireControls=2,measuredWindows=300,matchedTriples=100,
        profileProcesses=24,closedProfileNegativeControls=8,parentProfileNegativeControls=6,bundleNegativeControls=14,
        syntheticCpuProcesses=146,syntheticCpuStatesPerProcess=16,syntheticSectionsPerProcess=48,freshSourceUnits=722,nativeObjectReuse=False,rebuiltReplayProcesses=232,exports=205,profileSha256=sha(a.profile),
        nativeProviderSha256=native['providerSha256'],bundleManifestSha256=sha(a.bundle/'bundle.json'),bundleFiles=1732,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        publicSnapshotFormatChanged=False,productionGrantsChanged=False,irq100kMeasured=False,sdkBodiesPublished=False,
        fullRamPublished=True,ramEvidence=ram_evidence,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))

if __name__=='__main__':main()
