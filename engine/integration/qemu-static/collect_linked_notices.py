"""Publish artifact-bound notice triage without vendor bodies or binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    root=args.campaign.resolve();output=args.output.resolve()
    audit=root/'audit-binary-members'
    report=json.loads((audit/'report.json').read_text())
    controls=json.loads((root/'controls-binary/report.json').read_text())
    assert report['passed'] and controls['passed'] and len(controls['cases'])==15
    assert report['nativeUnits']==722 and report['nativeArchiveMembers']==265
    assert report['sdkArchiveMembers']==776 and report['sdkStandaloneObjects']==3
    assert report['sdkArchivesWithSelectedMembers']==21 and report['sdkPackagesWithLinkContributions']==9
    assert report['measuredDependencyFiles']==2161 and report['sdkFilesIncluded']==384
    assert report['noUnresolvedNativeResourceObject'] and report['nativeResourceUnits']==1
    relink=json.loads((audit/'relink.json').read_text())
    assert relink['passed'] and sha(audit/'relink.json')==report['relinkReportSha256']
    assert sha(audit/'provider.map')==report['mapSha256']==relink['mapSha256']
    for data in (report,controls):
        for name,digest in data['inputs'].items():assert sha(name)==digest,name
    for name,digest in report['artifacts'].items():assert sha(audit/name)==digest,name
    paths={}
    for name in ('report.json','relink.json','sdk-members.json','sdk-standalone.json','sdk-packages.json','native-units.json','notice-inputs.json'):
        paths['audit/'+name]=audit/name
    paths['controls/report.json']=root/'controls-binary/report.json'
    for path in (root/'controls-binary').glob('*.log'):paths['controls/'+path.name]=path
    paths['attempts/runtime-failure.json']=root/'runtime-failure.json'
    paths['attempts/before-runtime-guard.py']=root/'audit_linked_notices-before-runtime-guard.py'
    paths['attempts/relative-source-failure.json']=root/'audit-runtime314/failure.json'
    paths['attempts/before-relative-source-fix.py']=root/'audit-runtime314/owned-tool-before-relative-source-fix.py'
    paths['attempts/ar-binary-diagnosis.json']=root/'ar-binary-check/diagnosis.json'
    paths['attempts/before-binary-extraction-fix.py']=root/'audit-relative-sources/owned-tool-before-binary-extraction-fix.py'
    for name in ('audit_linked_notices.py','probe_linked_notices.py','collect_linked_notices.py','native_archive_profile.py'):
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
    inproc=Path(__file__).resolve().parents[1]/'inproc/license_notices.py'
    paths['owned-tools/license_notices.py']=inproc
    output.mkdir(parents=True,exist_ok=False)
    archive=output/'evidencia-texto.zip';table=[]
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED) as z:
        for name,path in sorted(paths.items()):
            raw=path.read_bytes();raw.decode('utf-8')
            assert b'\0' not in raw
            z.writestr(name,raw)
            table.append(dict(path=name,sha256=sha(path),bytes=len(raw)))
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(paths)
        for row in table:assert hashlib.sha256(z.read(row['path'])).hexdigest()==row['sha256']
    save(output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries=table,
        vendorBodiesPublished=False,binariesPublished=False,pcTelemetryPublished=False,
        nativeObjectReuseForDiagnosticRelink=True,licenseApproval=False,distributionApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
