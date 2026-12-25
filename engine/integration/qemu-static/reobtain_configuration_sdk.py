"""Retrieve exact configuration SDK archives from official HTTPS repositories.
Downloads stay private. No version substitutions or installed-file fallback.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import json
from pathlib import Path
import urllib.parse
import urllib.request
from native_packet_sdk import sha,save


def package_url(row):
    name=row['name']+'-'+row['version']+'-'+row['architecture']+'.pkg.tar.zst'
    assert '/' not in name and '\\' not in name and ':' not in name
    base='https://repo.msys2.org/mingw/ucrt64/' if row['name'].startswith('mingw-w64-ucrt-x86_64-') else 'https://repo.msys2.org/msys/x86_64/'
    return base+urllib.parse.quote(name,safe='~'),name


def download(url,path):
    assert not path.exists()
    request=urllib.request.Request(url,headers={'User-Agent':'LasecSimul-sdk-reproducibility/1'})
    with urllib.request.urlopen(request,timeout=30) as response,path.open('xb') as target:
        final=urllib.parse.urlsplit(response.url)
        assert final.scheme=='https' and final.hostname=='repo.msys2.org','unexpected download origin'
        count=0
        for chunk in iter(lambda:response.read(1024*1024),b''):
            count+=len(chunk)
            assert count<=100*1024*1024,'package exceeds explicit download limit'
            target.write(chunk)
        assert count>0,'empty download'
        return dict(url=url,finalUrl=response.url,status=response.status,bytes=count,
            etag=response.headers.get('ETag'),lastModified=response.headers.get('Last-Modified'))


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('package','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    descriptor=args.package/'configuration-sdk.json'
    assert sha(descriptor)==(args.package/'configuration-sdk.sha256').read_text().strip()
    model=json.loads(descriptor.read_text())
    assert model['schema']==1 and len(model['packages'])==61
    inputs={str(Path(__file__).resolve()):sha(Path(__file__)),str(descriptor.resolve()):sha(descriptor)}
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    (output/'payload').mkdir()
    rows=[]
    for row in model['packages']:
        url,name=package_url(row)
        record=dict(name=row['name'],version=row['version'],architecture=row['architecture'],passed=False,files=[])
        try:
            for suffix in ('','.sig'):
                path=output/'payload'/(name+suffix)
                metadata=download(url+suffix,path)
                metadata.update(file='payload/'+path.name,sha256=sha(path))
                record['files'].append(metadata)
                expected=row.get('signatureSha256' if suffix else 'archiveSha256')
                if expected:assert metadata['sha256']==expected,'download differs from accepted cached artifact'
            record['passed']=True
            print('retrieved exact package:',row['name'],flush=True)
        except Exception as error:
            record['error']=str(error)
            print('package retrieval failed:',row['name'],type(error).__name__,flush=True)
        rows.append(record)
        save(output/'progress.json',rows)
    for name,digest in inputs.items():assert sha(name)==digest,name
    passed=all(row['passed'] for row in rows)
    save(output/'report.json',dict(passed=passed,inputs=inputs,configurationSdkSha256=sha(descriptor),
        retrievedUtc=datetime.now(timezone.utc).isoformat(),packages=rows,requestedPackages=len(rows),
        retrievedPackages=sum(row['passed'] for row in rows),versionSubstitutions=False,
        originalPackageModified=False,installedSdkRead=False,networkUsed=True,
        signatureValidationPerformed=False,sourceCorrespondenceComplete=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=passed,retrievedPackages=sum(row['passed'] for row in rows),requestedPackages=len(rows))))
    if not passed:raise SystemExit(1)


if __name__=='__main__':main()
