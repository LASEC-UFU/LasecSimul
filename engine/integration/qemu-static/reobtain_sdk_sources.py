"""Retrieve exact SDK source packages and bind their recipes to binary BUILDINFO.
Never execute downloaded recipes. Source/package bodies remain private.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime,timezone
import hashlib
from html.parser import HTMLParser
import json
from pathlib import Path,PurePosixPath
import shutil
import urllib.parse
import urllib.request
import tarfile
from native_packet_sdk import sha,save,child
from native_sdk_packages import archive_name

ALGORITHMS={'sha256sums':'sha256','sha512sums':'sha512','b2sums':'blake2b','md5sums':'md5','sha1sums':'sha1'}


def fields(raw):
    result={}
    for line in raw.decode('utf-8').splitlines():
        line=line.strip()
        if line and not line.startswith('#') and ' = ' in line:
            key,value=line.split(' = ',1)
            result.setdefault(key,[]).append(value)
    return result


def tar_mode(path):return 'r|zst' if path.name.endswith('.zst') else 'r|*'


def binary_metadata(path):
    result={}
    with tarfile.open(path,tar_mode(path)) as stream:
        for member in stream:
            if member.name in ('.BUILDINFO','.PKGINFO'):
                assert member.isfile()
                raw=stream.extractfile(member).read()
                result[member.name]=dict(fields=fields(raw),sha256=hashlib.sha256(raw).hexdigest())
                if len(result)==2:break
    assert len(result)==2,'binary package provenance metadata absent'
    return result


class Links(HTMLParser):
    def __init__(self):super().__init__();self.links=set()
    def handle_starttag(self,tag,attrs):
        if tag=='a':
            for key,value in attrs:
                if key=='href' and value:self.links.add(urllib.parse.unquote(value))


def download(url,path,limit):
    assert not path.exists()
    request=urllib.request.Request(url,headers={'User-Agent':'LasecSimul-sdk-sources/1'})
    with urllib.request.urlopen(request,timeout=30) as response,path.open('xb') as output:
        parsed=urllib.parse.urlsplit(response.url)
        assert parsed.scheme=='https' and parsed.hostname=='repo.msys2.org'
        count=0
        for chunk in iter(lambda:response.read(1024*1024),b''):
            count+=len(chunk);assert count<=limit,'source download limit exceeded'
            output.write(chunk)
        assert count
        metadata=dict(url=url,finalUrl=response.url,bytes=count,status=response.status,
            lastModified=response.headers.get('Last-Modified'))
    metadata['sha256']=sha(path)
    return metadata


def source_inventory(path,expected_recipe):
    metadata={}
    header_names=set()
    with tarfile.open(path,tar_mode(path)) as stream:
        for member in stream:
            name=archive_name(member.name)
            assert name not in header_names,'duplicate source package member'
            header_names.add(name)
            if member.isfile() and PurePosixPath(name).name in ('PKGBUILD','.SRCINFO'):
                raw=stream.extractfile(member).read()
                metadata[name]=dict(sha256=hashlib.sha256(raw).hexdigest(),raw=raw)
    recipes=[name for name,row in metadata.items() if PurePosixPath(name).name=='PKGBUILD' and row['sha256']==expected_recipe]
    assert len(recipes)==1,'source recipe does not match binary BUILDINFO'
    recipe=recipes[0]
    root=PurePosixPath(recipe).parent
    info_name=(root/'.SRCINFO').as_posix()
    assert info_name in metadata,'source metadata absent beside matching recipe'
    info=fields(metadata[info_name]['raw'])
    algorithms={'sha256'}
    for key,algorithm in ALGORITHMS.items():
        if key in info or key+'_x86_64' in info:algorithms.add(algorithm)
    members={}
    with tarfile.open(path,tar_mode(path)) as stream:
        for member in stream:
            name=archive_name(member.name)
            row=dict(kind='file' if member.isfile() else 'directory' if member.isdir() else 'link',bytes=member.size)
            if member.isfile():
                hashes={algorithm:hashlib.new(algorithm) for algorithm in algorithms}
                with stream.extractfile(member) as source:
                    for chunk in iter(lambda:source.read(1024*1024),b''):
                        for value in hashes.values():value.update(chunk)
                row['digests']={algorithm:value.hexdigest() for algorithm,value in hashes.items()}
            elif member.issym() or member.islnk():row['link']=member.linkname
            members[name]=row
    checks=[]
    gaps=[]
    for suffix in ('','_x86_64'):
        sources=info.get('source'+suffix,[])
        for index,source in enumerate(sources):
            location=source.split('::',1)[-1]
            filename=source.split('::',1)[0] if '::' in source else PurePosixPath(urllib.parse.urlsplit(location).path).name
            assert filename and '/' not in filename and '\\' not in filename
            key=(root/filename).as_posix()
            present=key in members
            row=dict(source=source,member=key,present=present,checks=[])
            if not present:gaps.append(dict(source=source,reason='declared source absent'))
            for field,algorithm in ALGORITHMS.items():
                values=info.get(field+suffix)
                if values is None:continue
                assert len(values)==len(sources),'source/checksum array lengths differ'
                expected=values[index]
                if expected=='SKIP':row['checks'].append(dict(algorithm=algorithm,skipped=True));continue
                actual=members.get(key,{}).get('digests',{}).get(algorithm)
                equal=actual==expected.lower()
                row['checks'].append(dict(algorithm=algorithm,expected=expected,actual=actual,matched=equal))
                if not equal:gaps.append(dict(source=source,reason='declared checksum differs',algorithm=algorithm))
            if any(location.startswith(prefix) for prefix in ('git+','hg+','svn+','bzr+')):
                row['vcsCommitClosureProved']=False
            checks.append(row)
    return dict(recipe=recipe,recipeSha256=expected_recipe,sourceInfoSha256=metadata[info_name]['sha256'],
        sourceInfo=info,members=members,declaredInputs=checks,gaps=gaps,
        allDeclaredNonSkipChecksumsMatched=not gaps,recipesExecuted=False,
        vcsCommitClosureProved=False,sourceCorrespondenceComplete=False)


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('binary-package','output'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--reuse',type=Path)
    args=parser.parse_args()
    package=args.binary_package.resolve()
    descriptor=package/'configuration-sdk.json'
    assert sha(descriptor)==(package/'configuration-sdk.sha256').read_text().strip()
    model=json.loads(descriptor.read_text());assert model['schema']==2
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),descriptor)}
    binaries=[]
    groups={}
    for row in model['packages']:
        archive=child(package,row['archive'])
        assert sha(archive)==row['archiveSha256']
        data=binary_metadata(archive)
        build,info=(data[name]['fields'] for name in ('.BUILDINFO','.PKGINFO'))
        assert build['pkgname']==info['pkgname']==[row['name']]
        assert build['pkgver']==info['pkgver']==[row['version']]
        base=build['pkgbase'][0];assert info['pkgbase']==[base]
        recipe=build['pkgbuild_sha256sum'][0]
        namespace='mingw' if row['name'].startswith('mingw-w64-ucrt-x86_64-') else 'msys'
        key=(namespace,base,row['version'])
        group=groups.setdefault(key,dict(namespace=namespace,base=base,version=row['version'],recipeSha256=recipe,binaries=[]))
        assert group['recipeSha256']==recipe,'same package base/version has different recipe identities'
        group['binaries'].append(row['name'])
        binaries.append(dict(name=row['name'],version=row['version'],base=base,namespace=namespace,
            archiveSha256=sha(archive),metadataSha256={key:value['sha256'] for key,value in data.items()},recipeSha256=recipe))
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    (output/'payload').mkdir();(output/'source-inventories').mkdir()
    previous={}
    signed_previous={}
    if args.reuse:
        old=json.loads((args.reuse/'report.json').read_text())
        assert old['passed'] and old['binaryPackages']==len(binaries)
        previous={(row['namespace'],row['base'],row['version']):row for row in old['sourcePackages']}
        signature_file=args.reuse/'sdk-packages.json'
        assert sha(signature_file)==(args.reuse/'sdk-packages.sha256').read_text().strip()
        signed_previous={(row['name'],row['version']):row for row in json.loads(signature_file.read_text())['packages']}
        inputs[str((args.reuse/'report.json').resolve())]=sha(args.reuse/'report.json')
        inputs[str(signature_file.resolve())]=sha(signature_file)
    indexes={}
    for namespace in ('msys','mingw'):
        path=output/(namespace+'-source-index.html')
        if args.reuse:shutil.copy2(args.reuse/path.name,path)
        else:download('https://repo.msys2.org/'+namespace+'/sources/',path,20*1024*1024)
        parser_links=Links();parser_links.feed(path.read_text());indexes[namespace]=parser_links.links
    results=[]
    signature_rows=[]
    corrections=[]
    for index,group in enumerate(groups.values()):
        record=dict(group,passed=False)
        try:
            stem=group['base']+'-'+group['version']+'.src.tar.'
            names=[stem+extension for extension in ('zst','xz','gz','bz2') if stem+extension in indexes[group['namespace']]]
            assert names,'exact source package absent from official index'
            name=names[0]
            assert name+'.sig' in indexes[group['namespace']],'source package signature absent'
            assert '/' not in name and '\\' not in name and ':' not in name
            archive=output/'payload'/name
            signature=archive.with_name(name+'.sig')
            url='https://repo.msys2.org/'+group['namespace']+'/sources/'+urllib.parse.quote(name,safe='~')
            if args.reuse:
                old=previous[(group['namespace'],group['base'],group['version'])]
                signed=signed_previous[(group['base'],group['version'])]
                assert old['passed'] and old['recipeSha256']==group['recipeSha256']
                for field,target,expected in (('archive',archive,signed['archiveSha256']),('signature',signature,signed['signatureSha256'])):
                    source=child(args.reuse.resolve(),'payload/'+target.name)
                    assert sha(source)==expected,'reused source payload differs from sealed signature descriptor'
                    shutil.copy2(source,target)
                    record[field]=dict(old[field],sha256=sha(target),reused=True)
                    if old[field]['sha256']!=sha(target):
                        corrections.append(dict(base=group['base'],field=field,oldRecordedSha256=old[field]['sha256'],
                            correctedSha256=sha(target),reason='original receipt hashed a buffered file before close'))
                evidence_file_old=child(args.reuse.resolve(),old['sourceInventory'])
                assert sha(evidence_file_old)==old['sourceInventorySha256']
                evidence=json.loads(evidence_file_old.read_text())
                assert evidence['recipeSha256']==group['recipeSha256']
            else:
                record['archive']=download(url,archive,512*1024*1024)
                record['signature']=download(url+'.sig',signature,1024*1024)
                evidence=source_inventory(archive,group['recipeSha256'])
            evidence_file=output/'source-inventories'/('%02d.json'%index)
            save(evidence_file,evidence)
            record.update(sourceInventory=evidence_file.relative_to(output).as_posix(),sourceInventorySha256=sha(evidence_file),
                allDeclaredNonSkipChecksumsMatched=evidence['allDeclaredNonSkipChecksumsMatched'],
                declaredInputs=len(evidence['declaredInputs']),gaps=len(evidence['gaps']),passed=True)
            signature_rows.append(dict(name=group['base'],version=group['version'],archive='payload/'+name,
                archiveSha256=sha(archive),signatureSha256=sha(signature)))
            print('retrieved source recipe:',group['base'],group['version'],'gaps',record['gaps'],flush=True)
        except Exception as error:
            record['error']=str(error)
            print('source retrieval failed:',group['base'],type(error).__name__,str(error)[:100],flush=True)
        results.append(record);save(output/'progress.json',results)
    for name,digest in inputs.items():assert sha(name)==digest,name
    signatures=dict(schema=1,packages=signature_rows)
    save(output/'sdk-packages.json',signatures)
    (output/'sdk-packages.sha256').write_text(sha(output/'sdk-packages.json')+'\n')
    save(output/'report.json',dict(passed=all(row['passed'] for row in results),inputs=inputs,
        retrievedUtc=datetime.now(timezone.utc).isoformat(),binaries=binaries,sourcePackages=results,
        requestedSources=len(groups),retrievedSources=sum(row['passed'] for row in results),binaryPackages=len(binaries),
        recipesExecuted=False,signatureValidationPerformed=False,networkUsed=not bool(args.reuse),
        reusedSourcePayloads=bool(args.reuse),receiptHashCorrections=corrections,
        sourceCorrespondenceComplete=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(binaryPackages=len(binaries),sourcePackages=len(groups),retrievedSources=sum(row['passed'] for row in results))))
    if not all(row['passed'] for row in results):raise SystemExit(1)


if __name__=='__main__':main()
