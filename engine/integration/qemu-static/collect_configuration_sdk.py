"""Publish structured relocated configure proof, excluding vendor/runtime bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save
from configuration_sdk_provider import inventory


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    root=args.campaign.resolve()
    output=args.output.resolve()
    archive_only=(root/'archive-only-package').is_dir()
    package=root/('archive-only-package' if archive_only else 'configuration-package-helpers')
    control_root=root/('v1-regression-controls' if archive_only else 'controls')
    paths={
        'sdk/recipe.json':package/'configuration-sdk.json',
        'sdk/recipe.sha256':package/'configuration-sdk.sha256',
        'sdk/signature-recipe.json':package/'sdk-packages.json',
        'reports/capture.json':package/('preparation-report.json' if archive_only else 'capture-report.json'),
        'reports/restoration.json':root/'msys64-restoration.json',
        'reports/signatures.json':root/'msys64-signatures/report.json',
        'reports/controls.json':control_root/'report.json',
        'reports/configuration.json':root/'configuration-build/report.json',
        'reports/verification.json':root/'verification/report.json',
        'reports/smoke.json':root/'smoke/report.json'}
    reports={name:json.loads(paths['reports/'+name+'.json'].read_text()) for name in ('capture','restoration','signatures','controls','configuration','verification','smoke')}
    assert all(report['passed'] for report in reports.values())
    assert reports['capture']['files']==reports['restoration']['files']==reports['verification']['sdkFiles']
    assert reports['signatures']['verifiedPackages']==(61 if archive_only else reports['capture']['cachedArchives'])
    assert len(reports['controls']['cases'])==8 and reports['configuration']['freshGeneratorCommandsMatched']==287
    assert reports['verification']['sdkUnchanged'] and reports['verification']['originalRuntimePrefixesAbsent']
    model=json.loads(paths['sdk/recipe.json'].read_text())
    assert inventory(root/'msys64')==model['files'],'SDK changed after verification/smoke'
    assert sha(paths['sdk/recipe.json'])==reports['capture']['configurationSdkSha256']==reports['restoration']['configurationSdkSha256']
    assert reports['signatures']['sdkPackageRecipeSha256']==sha(paths['sdk/signature-recipe.json'])
    if archive_only:
        assert model['schema']==2 and model['localFiles']=={} and 'localArchive' not in model
        assert reports['capture']['localFiles']==0 and reports['capture']['allArchivesReobtained']
        paths['reports/retrieval.json']=root/'downloads/report.json'
        paths['reports/archive-only-controls.json']=root/'v2-controls/report.json'
        paths['reports/public-metadata-seed.json']=root/'metadata-seed-report.json'
        paths['reports/public-metadata-preparation.json']=root/'from-public-metadata/preparation-report.json'
        retrieval=json.loads(paths['reports/retrieval.json'].read_text())
        controls=json.loads(paths['reports/archive-only-controls.json'].read_text())
        assert retrieval['passed'] and retrieval['retrievedPackages']==retrieval['requestedPackages']==61
        assert controls['passed'] and len(controls['cases'])==5
        seed=json.loads(paths['reports/public-metadata-seed.json'].read_text())
        prepared=json.loads(paths['reports/public-metadata-preparation.json'].read_text())
        assert seed['passed'] and not seed['originalPayloadsPresent'] and prepared['passed']
        source_manifest=Path(__file__).resolve().parents[3]/'docs/auditoria/execucao/r02-sdk-configuracao/manifesto.json'
        assert seed['sourceEvidenceSha256']==json.loads(source_manifest.read_text())['archiveSha256']
        assert {path.name for path in (root/'public-metadata-seed').iterdir()}=={'configuration-sdk.json','configuration-sdk.sha256'}
        assert sha(root/'from-public-metadata/configuration-sdk.json')==sha(paths['sdk/recipe.json'])
        for report in (retrieval,controls,prepared):
            for name,digest in report['inputs'].items():assert sha(name)==digest,name
        receipts={row['name']:row for row in retrieval['packages']}
        for row in model['packages']:
            assert row['source']=='cached-package'
            receipt=receipts[row['name']]
            assert receipt['version']==row['version'] and receipt['passed']
            assert receipt['files'][0]['sha256']==row['archiveSha256']
            assert receipt['files'][1]['sha256']==row['signatureSha256']
    for report in (reports['capture'],reports['signatures'],reports['controls']):
        for name,digest in report['inputs'].items():assert sha(name)==digest,name
    for name in ('commands.json','launch.json','header-comparisons.json','compile-graph.json',
        'compiler-descriptors.json','generator-descriptors.json','source-materialization.json'):
        paths['configuration/'+name]=root/'configuration-build'/name
    paths['smoke/commands.json']=root/'smoke/commands.json'
    for path in control_root.glob('*/result.log'):
        paths['controls/'+path.parent.name+'/result.log']=path
    if archive_only:
        for path in (root/'v2-controls').glob('*/result.log'):
            paths['archive-only-controls/'+path.parent.name+'/result.log']=path
    else:
        for name in ('failure.json','owned-tool-before-correction.py'):
            paths['first-attempt/'+name]=root/'configuration-package'/name
    tools=('configuration_sdk_provider.py','probe_configuration_sdk_provider.py','verify_configuration_sdk.py',
        'collect_configuration_sdk.py','native_sdk_packages.py','native_sdk_signatures.py','smoke_native_sdk_packages.py')
    if archive_only:tools+=('reobtain_configuration_sdk.py','archive_only_configuration_sdk.py','probe_archive_only_configuration_sdk.py')
    for name in tools:
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
    output.mkdir(parents=True,exist_ok=False)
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
        thirdPartyBodiesPublished=False,runtimeAndPackageBodiesPublished=False,binariesPublished=False,
        pcTelemetryPublished=False,allRuntimePackagesReobtainable=archive_only,sourceCorrespondenceComplete=False,
        licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
