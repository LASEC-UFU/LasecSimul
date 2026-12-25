"""Publish source-package provenance and checks, never vendor source bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save,child


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    root=args.campaign.resolve();output=args.output.resolve()
    sources=root/'retrieved-sealed';verification=root/'verification-complete'
    paths={
        'reports/retrieval.json':sources/'report.json',
        'reports/verification.json':verification/'report.json',
        'reports/signatures.json':verification/'signatures/report.json',
        'reports/controls.json':root/'controls-complete/report.json',
        'source-signature-recipe.json':sources/'sdk-packages.json',
        'attempts/first-retrieval.json':root/'retrieved/report.json',
        'attempts/second-verification.json':root/'verification-sealed/report.json',
        'attempts/reobtain-v1.py':root/'reobtain_sdk_sources-v1.py',
        'attempts/verify-v1.py':root/'verify_sdk_source_packages-v1.py',
        'attempts/verify-v2.py':root/'verify_sdk_source_packages-v2.py'}
    reports={name:json.loads(paths['reports/'+name+'.json'].read_text()) for name in ('retrieval','verification','signatures','controls')}
    assert all(report['passed'] for report in reports.values())
    retrieval=reports['retrieval'];checked=reports['verification']
    assert retrieval['binaryPackages']==checked['binaryPackages']==61
    assert retrieval['requestedSources']==retrieval['retrievedSources']==checked['sourcePackages']==reports['signatures']['verifiedPackages']==59
    assert checked['unresolved']==[] and len(reports['controls']['cases'])==15
    assert sha(paths['reports/signatures.json'])==checked['signatureReportSha256']
    assert reports['signatures']['sdkPackageRecipeSha256']==sha(paths['source-signature-recipe.json'])
    vcs=sum(len(row['vcsExports']) for row in checked['packages'])
    assert vcs==5 and all(export['passed'] for row in checked['packages'] for export in row['vcsExports'])
    for report in reports.values():
        for name,digest in report.get('inputs',{}).items():assert sha(name)==digest,name
    for row in retrieval['sourcePackages']:
        path=child(sources,row['sourceInventory'])
        assert sha(path)==row['sourceInventorySha256']
        data=json.loads(path.read_text())
        assert data['recipeSha256']==row['recipeSha256']
        paths['source-inventories/'+path.name]=path
    for path in verification.glob('git-*/report.json'):
        paths['git-exports/'+path.parent.name+'.json']=path
    for path in (root/'controls-complete').glob('*.json'):
        if path.name!='report.json':paths['controls/'+path.name]=path
    for name in ('reobtain_sdk_sources.py','verify_sdk_source_packages.py','probe_sdk_source_packages.py',
        'collect_sdk_source_packages.py','native_sdk_signatures.py'):
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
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
        sourceAndPatchBodiesPublished=False,sourcePackageBodiesPublished=False,binariesPublished=False,
        keyringBodiesPublished=False,pcTelemetryPublished=False,sourceCorrespondenceComplete=False,
        licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
