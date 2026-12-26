"""Publish single serialization, closed recipe and fresh replay evidence.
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


def main():
    p=argparse.ArgumentParser(description=__doc__)
    names=('build','functional','performance','native','verification','replay','profile','bundle','bundle-controls','profile-controls','parent-profile-controls','output')
    for name in names:p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();paths={name:getattr(a,name) for name in ('build','functional','performance','native','verification','replay','bundle_controls','profile_controls','parent_profile_controls')}
    reports={name:json.loads(file.read_text(encoding='utf-8')) for name,file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    build,functional,performance,native,replay=(reports[name] for name in ('build','functional','performance','native','replay'))
    assert functional['functionalProcesses']==470 and functional['negativeControls']==2
    assert performance['measuredWindows']==420 and performance['matchedTriples']==140
    assert native['sourceUnits']==722 and not native['nativeObjectReuse'] and replay['functionalProcesses']==232
    assert reports['verification']['nativeReportSha256']==sha(a.native)
    assert len(reports['bundle_controls']['controls'])==12 and reports['profile_controls']['negativeControls']==reports['parent_profile_controls']['negativeControls']==6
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
    for name in ('arm_snapshot.c','arm_snapshot_internal.h','arm_checkpoint.inc'):
        file=ROOT/'engine/cpu/tcg'/name;assert sha(file)==build['inputs'][str(file)],file
    profile=json.loads(a.profile.read_text());assert profile['version']==5 and sha(a.profile)=='c68c003a3a2169f18c2cc5c9f1ecda709c5376535cddebaa0c889567bdde66c1'
    bundle=json.loads((a.bundle/'bundle.json').read_text());assert len(bundle['files'])==1725
    for file,digest in bundle['files'].items():assert sha(a.bundle/file)==digest,file
    payload={}
    def add(name,file,digest=None):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        if digest:assert hashlib.sha256(data).hexdigest()==digest,file
        payload[name]=data
    for name,file in paths.items():add('reports/'+name+'.json',file)
    add('bundle/bundle.json',a.bundle/'bundle.json');add('bundle/bundle.sha256',a.bundle/'bundle.sha256')
    for file in a.profile.parent.rglob('*'):
        if file.is_file():add('profile/'+file.relative_to(a.profile.parent).as_posix(),file)
    for key in ('functional','performance','replay'):
        report=reports[key]
        for row in report['commands']:
            if row['name'].startswith('compile-'):continue
            file=Path(row['log']);add(key+'/logs/'+file.name,file,report['artifacts'][str(file)])
        for file,digest in report['artifacts'].items():
            path=Path(file)
            if path.suffix=='.json':add(key+'/states/'+path.name,path,digest)
    for file in cost['references'].values():add('reference/'+Path(file['file']).name,file['file'],file['sha256'])
    for label in ('bundle_controls','profile_controls','parent_profile_controls'):
        report=reports[label]
        for row in report.get('commands',[]):
            file=Path(row['log']);file=file if file.is_absolute() else paths[label].parent/file
            add(label+'/'+file.name,file,row.get('logSha256'))
    project_files={ROOT/'engine/cpu/tcg'/name for name in ('arm_snapshot.c','arm_snapshot_internal.h','arm_checkpoint.inc')}
    project_files.update(ROOT/'engine/integration/qemu-static'/name for name in (
        'build_single_capture.py','test_single_capture.py','measure_single_capture.py','native_single_capture_update.py',
        'native_owned_update.py','native_owned_bundle.py','test_native_owned_bundle.py','test_native_single_capture_update.py',
        'test_native_checkpoint_update.py','verify_native_owned_build.py','test_rebuilt_single_capture.py','publish_single_capture.py'))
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
    save(a.output/'manifesto.json',dict(passed=True,functionalProcesses=470,negativeWireControls=2,measuredWindows=420,matchedTriples=140,
        profileProcesses=24,closedProfileNegativeControls=6,parentProfileNegativeControls=6,bundleNegativeControls=12,
        freshSourceUnits=722,nativeObjectReuse=False,rebuiltReplayProcesses=232,exports=205,profileSha256=sha(a.profile),
        nativeProviderSha256=native['providerSha256'],bundleManifestSha256=sha(a.bundle/'bundle.json'),bundleFiles=1725,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        publicSnapshotFormatChanged=False,productionGrantsChanged=False,irq100kMeasured=False,sdkBodiesPublished=False,
        pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))

if __name__=='__main__':main()
