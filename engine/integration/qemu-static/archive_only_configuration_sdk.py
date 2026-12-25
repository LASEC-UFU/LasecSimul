"""Replace local configuration SDK runtime copies with reobtained archives.
Descriptor v2 contains no local-file tar or installed-file fallback.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
from native_packet_sdk import sha,save,child
from native_sdk_packages import inspect_archive,resolved_member


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('package','downloads','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    descriptor=args.package/'configuration-sdk.json'
    assert sha(descriptor)==(args.package/'configuration-sdk.sha256').read_text().strip()
    parent=json.loads(descriptor.read_text())
    retrieval=json.loads((args.downloads/'report.json').read_text())
    assert parent['schema']==1 and retrieval['passed']
    assert retrieval['configurationSdkSha256']==sha(descriptor)
    assert retrieval['retrievedPackages']==retrieval['requestedPackages']==len(parent['packages'])==61
    rows={(row['name'],row['version'],row['architecture']):row for row in retrieval['packages']}
    assert len(rows)==61
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),descriptor,args.downloads/'report.json')}
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    (output/'payload').mkdir()
    model=copy.deepcopy(parent)
    model['schema']=2
    model['localFiles']={}
    model.pop('localArchive');model.pop('localArchiveSha256')
    model['allRuntimePackagesReobtainable']=True
    for row in model['packages']:
        receipt=rows[(row['name'],row['version'],row['architecture'])]
        assert receipt['passed'] and len(receipt['files'])==2
        archive_receipt,signature_receipt=receipt['files']
        archive=child(args.downloads.resolve(),archive_receipt['file'])
        signature=child(args.downloads.resolve(),signature_receipt['file'])
        assert sha(archive)==archive_receipt['sha256'] and sha(signature)==signature_receipt['sha256']
        members,info,info_sha=inspect_archive(archive)
        assert info['pkgname']==[row['name']] and info['pkgver']==[row['version']] and info['arch']==[row['architecture']]
        for name in row['selectedFiles']:resolved_member(members,name)
        if row['source']=='cached-package':
            assert row['archiveSha256']==sha(archive) and row['signatureSha256']==sha(signature)
        for source in (archive,signature):shutil.copy2(source,output/'payload'/source.name)
        row.update(source='cached-package',archive='payload/'+archive.name,archiveSha256=sha(archive),
            signatureSha256=sha(signature),pkginfoSha256=info_sha,archivedFiles=dict(row['selectedFiles']),
            archiveUrl=archive_receipt['url'],signatureUrl=signature_receipt['url'])
        row.pop('localAliasExceptions',None)
    assert model['files']==parent['files'] and all(row['source']=='cached-package' for row in model['packages'])
    save(output/'configuration-sdk.json',model)
    (output/'configuration-sdk.sha256').write_text(sha(output/'configuration-sdk.json')+'\n')
    signatures=dict(schema=1,packages=[{key:row[key] for key in ('name','version','archive','archiveSha256','signatureSha256')} for row in model['packages']])
    save(output/'sdk-packages.json',signatures)
    (output/'sdk-packages.sha256').write_text(sha(output/'sdk-packages.json')+'\n')
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(output/'preparation-report.json',dict(passed=True,inputs=inputs,parentConfigurationSdkSha256=sha(descriptor),
        configurationSdkSha256=sha(output/'configuration-sdk.json'),packages=61,files=len(model['files']),
        localFiles=0,localFileTarPresent=False,fileSelectionChanged=False,allArchivesReobtained=True,
        signatureValidationPerformed=False,sourceCorrespondenceComplete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,packages=61,files=len(model['files']),localFiles=0)))


if __name__=='__main__':main()
