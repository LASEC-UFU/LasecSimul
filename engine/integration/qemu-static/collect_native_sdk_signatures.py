"""Publish SDK signature verification metadata without keyring/package bodies.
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
    root=args.campaign.resolve()
    output=args.output.resolve()
    provision=root/'verified-provision'
    signatures=provision/'signatures'
    paths={
        'reports/provision.json':provision/'report.json',
        'reports/signatures.json':signatures/'report.json',
        'reports/restoration.json':provision/'restored sdk with spaces-restoration.json',
        'reports/controls.json':root/'controls/report.json',
        'reports/smoke.json':root/'verified-smoke/report.json',
        'commands/provision.json':provision/'command.json',
        'commands/signatures.json':signatures/'commands.json',
        'commands/smoke.json':root/'verified-smoke/commands.json'}
    reports={name:json.loads(paths['reports/'+name+'.json'].read_text()) for name in ('provision','signatures','restoration','controls','smoke')}
    assert all(report['passed'] for report in reports.values())
    assert reports['provision']['signaturesVerifiedBeforeSdkCreation']
    assert reports['signatures']['verifiedPackages']==19 and reports['restoration']['files']==442
    assert reports['smoke']['sdkFilesVerified']==442 and len(reports['controls']['cases'])==13
    assert reports['signatures']['sdkPackageRecipeSha256']==reports['restoration']['sdkPackageRecipeSha256']
    assert sha(paths['reports/signatures.json'])==reports['provision']['signatureReportSha256']
    assert sha(paths['reports/restoration.json'])==reports['provision']['sdkRestoreReportSha256']
    for report in (reports['provision'],reports['signatures'],reports['controls']):
        for name,digest in report['inputs'].items():assert sha(name)==digest,name
    for path in signatures.glob('verify-*.stdout'):
        paths['signature-status/'+path.name]=path
    for path in (root/'controls').glob('*/result.log'):
        paths['controls/'+path.parent.name+'/result.log']=path
    for path in (root/'controls').glob('*/provision/signatures/verify-00.stdout'):
        paths['controls/'+path.parents[2].name+'/gpg-status.stdout']=path
    for name in ('native_sdk_signatures.py','provision_signed_native_sdk.py','probe_native_sdk_signatures.py',
        'collect_native_sdk_signatures.py','native_sdk_packages.py','smoke_native_sdk_packages.py'):
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
    output.mkdir(parents=True,exist_ok=False)
    archive=output/'evidencia-texto.zip'
    rows=[]
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED) as z:
        for name,path in sorted(paths.items()):
            raw=path.read_bytes();raw.decode('utf-8')
            assert b'\0' not in raw
            z.writestr(name,raw)
            rows.append(dict(path=name,sha256=sha(path),bytes=len(raw)))
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(paths)
        for row in rows:assert hashlib.sha256(z.read(row['path'])).hexdigest()==row['sha256']
    save(output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries=rows,
        packageBodiesPublished=False,keyringBodiesPublished=False,binariesPublished=False,pcTelemetryPublished=False,
        externalTrustAnchorEstablished=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(rows),archiveSha256=sha(archive))))


if __name__=='__main__':main()
