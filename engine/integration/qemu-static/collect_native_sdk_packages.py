"""Publish package identities and owned SDK provisioning evidence, no payloads.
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
    for name in ('campaign','native','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    root=args.campaign.resolve()
    output=args.output.resolve()
    paths={
        'package/recipe.json':root/'sdk-package/sdk-packages.json',
        'package/recipe.sha256':root/'sdk-package/sdk-packages.sha256',
        'reports/capture.json':root/'sdk-package/capture-report.json',
        'reports/restoration.json':root/'restored sdk with spaces-restoration.json',
        'reports/controls.json':root/'controls/report.json',
        'reports/smoke.json':root/'smoke-dll/report.json',
        'smoke/commands.json':root/'smoke-dll/commands.json',
        'smoke/probe.c':root/'smoke-dll/probe.c',
        'smoke/probe.rc':root/'smoke-dll/probe.rc'}
    reports={name:json.loads(paths['reports/'+name+'.json'].read_text()) for name in ('capture','restoration','controls','smoke')}
    assert all(report['passed'] for report in reports.values())
    model=json.loads(paths['package/recipe.json'].read_text())
    descriptor_sha=sha(paths['package/recipe.json'])
    assert descriptor_sha==reports['capture']['sdkPackageRecipeSha256']==reports['restoration']['sdkPackageRecipeSha256']
    assert len(model['packages'])==19 and len(model['sdkFiles'])==442
    assert len(reports['controls']['cases'])==12 and reports['smoke']['sdkFilesVerified']==442
    native=json.loads(args.native.read_text())
    assert native['passed'] and native['sourceUnits']==722 and not native['nativeObjectReuse']
    assert native['recipeSha256']==model['nativeRecipeSha256']==reports['smoke']['nativeRecipeSha256']
    expected={str((Path(native['sdkRoot'])/name).resolve()):digest for name,digest in model['sdkFiles'].items()}
    assert expected==native['externalHashes'],'SDK package bytes differ from accepted native build'
    for report in (reports['capture'],reports['controls']):
        for name,digest in report['inputs'].items():assert sha(name)==digest,name
    for path in (root/'controls').glob('*/result.log'):
        paths['controls/'+path.parent.name+'/result.log']=path
    for label in ('smoke','smoke-provider-headers','smoke-lean'):
        for name in ('failure.json','owned-tool-before-correction.py','commands.json'):
            paths['attempts/'+label+'/'+name]=root/label/name
    for name in ('native_sdk_packages.py','probe_native_sdk_packages.py','smoke_native_sdk_packages.py','collect_native_sdk_packages.py'):
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
    output.mkdir(parents=True,exist_ok=False)
    save(output/'native-reference.json',dict(passed=True,nativeReportSha256=sha(args.native),
        nativeRecipeSha256=native['recipeSha256'],providerSha256=native['providerSha256'],
        sdkFilesEqualToAcceptedNativeBuild=442,newNativeBuildPerformed=False,
        referenceEvidence='r02-build-fontes-reconstruidos',fullAuditComplete=False))
    paths['reports/native-reference.json']=output/'native-reference.json'
    archive=output/'evidencia-texto.zip'
    table=[]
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
        thirdPartyBodiesPublished=False,packageArchivesPublished=False,binariesPublished=False,
        pcTelemetryPublished=False,signatureValidationPerformed=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
