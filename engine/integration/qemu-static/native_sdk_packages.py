"""Provision the pinned 442-file ARM compiler SDK from cached MSYS2 packages.
No package installation scripts are executed. Payloads remain private.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path,PurePosixPath
import shutil
import sys
import tarfile
from native_packet_sdk import packet,sdk_files,sha,save,child


def db_fields(path):
    result={}
    field=None
    for line in path.read_text(encoding='utf-8').splitlines():
        if line.startswith('%') and line.endswith('%'):
            field=line.strip('%')
            result[field]=[]
        elif line and field:result[field].append(line)
    return result


def archive_name(name):
    path=PurePosixPath(name)
    assert name and not path.is_absolute() and '..' not in path.parts
    assert '\\' not in name and ':' not in name,'unsafe package member'
    return path.as_posix()


def inspect_archive(archive):
    members={}
    info_raw=None
    with tarfile.open(archive,'r|zst') as stream:
        for entry in stream:
            name=archive_name(entry.name)
            assert name not in members,'duplicate package member'
            kind='file' if entry.isfile() else 'directory' if entry.isdir() else 'hardlink' if entry.islnk() else 'symlink' if entry.issym() else 'unsupported'
            members[name]=dict(kind=kind,link=entry.linkname,bytes=entry.size)
            if name=='.PKGINFO':
                assert kind=='file'
                info_raw=stream.extractfile(entry).read()
    assert info_raw is not None,'package metadata absent'
    info={}
    for line in info_raw.decode('utf-8').splitlines():
        if line and not line.startswith('#'):
            key,value=line.split(' = ',1)
            info.setdefault(key,[]).append(value)
    return members,info,hashlib.sha256(info_raw).hexdigest()


def resolved_member(members,name,seen=None):
    name=archive_name(name)
    seen=set() if seen is None else seen
    assert name not in seen,'package link cycle'
    seen.add(name)
    assert name in members,'package member missing'
    member=members[name]
    if member['kind']=='file':return name
    assert member['kind'] in ('hardlink','symlink'),'unsupported selected package member'
    target=member['link']
    if member['kind']=='symlink':
        target=(PurePosixPath(name).parent/target).as_posix()
    return resolved_member(members,archive_name(target),seen)


def extract_selected(archive,selected,output,metadata):
    members,info,digest=inspect_archive(archive)
    assert digest==metadata['pkginfoSha256'] and info==metadata['pkginfo'],'package metadata changed'
    targets={}
    for name,expected in selected.items():
        key=resolved_member(members,'ucrt64/'+name)
        targets.setdefault(key,[]).append((name,expected))
    completed=set()
    with tarfile.open(archive,'r|zst') as stream:
        for entry in stream:
            key=archive_name(entry.name)
            if key not in targets:continue
            assert entry.isfile()
            destinations=[]
            try:
                for name,expected in targets[key]:
                    path=child(output,name)
                    assert not path.exists(),'duplicate SDK destination'
                    path.parent.mkdir(parents=True,exist_ok=True)
                    destinations.append((name,expected,path,path.open('wb')))
                digest=hashlib.sha256()
                with stream.extractfile(entry) as source:
                    for chunk in iter(lambda:source.read(1024*1024),b''):
                        digest.update(chunk)
                        for _,_,_,handle in destinations:handle.write(chunk)
            finally:
                for _,_,_,handle in destinations:handle.close()
            for name,expected,path,_ in destinations:
                assert digest.hexdigest()==expected and sha(path)==expected,('SDK bytes differ from pinned recipe',name)
                completed.add(name)
    assert completed==set(selected),'selected SDK files absent'


def capture(args):
    root=args.packet.resolve()
    recipe=packet(root)
    assert recipe['version']==8 and len(recipe['sdkFiles'])==442
    sdk_files(recipe,args.sdk_root.resolve())
    wanted={'ucrt64/'+name for name in recipe['sdkFiles']}
    owners={name:[] for name in wanted}
    database=args.database.resolve()
    records={}
    for directory in database.iterdir():
        if not (directory/'files').is_file():continue
        names=set(db_fields(directory/'files').get('FILES',[]))&wanted
        if not names:continue
        fields=db_fields(directory/'desc')
        records[directory.name]=dict(directory=directory,fields=fields,names=names)
        for name in names:owners[name].append(directory.name)
    assert all(len(values)==1 for values in owners.values()),'SDK ownership missing or ambiguous'
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    (output/'payload').mkdir()
    packages=[]
    inputs={str(Path(__file__).resolve()):sha(Path(__file__)),str(root/'recipe.json'):sha(root/'recipe.json'),str(Path(sys.executable).resolve()):sha(sys.executable)}
    for key,row in sorted(records.items()):
        fields=row['fields']
        name,version,architecture=(fields[field][0] for field in ('NAME','VERSION','ARCH'))
        filename=name+'-'+version+'-'+architecture+'.pkg.tar.zst'
        archive=child(args.cache.resolve(),filename)
        assert archive.is_file(),('cached package absent',filename)
        for filename_db in ('desc','files'):
            source=row['directory']/filename_db
            inputs[str(source)]=sha(source)
        target=output/'payload'/filename
        shutil.copy2(archive,target)
        assert sha(target)==sha(archive)
        members,info,info_sha=inspect_archive(target)
        assert info['pkgname']==[name] and info['pkgver']==[version] and info['arch']==[architecture],'package identity mismatch'
        selected={name.removeprefix('ucrt64/'):recipe['sdkFiles'][name.removeprefix('ucrt64/')] for name in sorted(row['names'])}
        for selected_name in selected:resolved_member(members,'ucrt64/'+selected_name)
        signature=archive.with_name(archive.name+'.sig')
        signature_sha=None
        if signature.is_file():
            shutil.copy2(signature,target.with_name(target.name+'.sig'))
            signature_sha=sha(signature)
        packages.append(dict(name=name,version=version,architecture=architecture,archive='payload/'+filename,
            archiveSha256=sha(target),bytes=target.stat().st_size,signatureSha256=signature_sha,
            pkginfo=info,pkginfoSha256=info_sha,installedLicenses=fields.get('LICENSE',[]),selectedFiles=selected,
            localDatabaseSha256={filename_db:sha(row['directory']/filename_db) for filename_db in ('desc','files')}))
        print('bound package:',name,len(selected),flush=True)
    model=dict(schema=1,nativeRecipeSha256=sha(root/'recipe.json'),sdkFiles=recipe['sdkFiles'],packages=packages,
        signatureValidationPerformed=False,packageScriptsExecuted=False,sourceCorrespondenceComplete=False,licenseApproval=False)
    save(output/'sdk-packages.json',model)
    (output/'sdk-packages.sha256').write_text(sha(output/'sdk-packages.json')+'\n',encoding='utf-8')
    for filename,digest in inputs.items():assert sha(filename)==digest,filename
    sdk_files(recipe,args.sdk_root.resolve())
    save(output/'capture-report.json',dict(passed=True,inputs=inputs,sdkPackageRecipeSha256=sha(output/'sdk-packages.json'),
        packages=len(packages),selectedFiles=len(recipe['sdkFiles']),installedSdkUnchanged=True,
        packageScriptsExecuted=False,networkUsed=False,sourceCorrespondenceComplete=False,fullAuditComplete=False))


def restore(args):
    package=args.package.resolve()
    descriptor=package/'sdk-packages.json'
    assert sha(descriptor)==(package/'sdk-packages.sha256').read_text().strip(),'SDK package descriptor changed'
    model=json.loads(descriptor.read_text())
    assert model['schema']==1 and not model['packageScriptsExecuted']
    seen={}
    for row in model['packages']:
        archive=child(package,row['archive'])
        assert sha(archive)==row['archiveSha256'],'SDK package archive changed'
        for name,digest in row['selectedFiles'].items():
            assert name not in seen,'duplicate SDK ownership'
            child(args.output.resolve(),name)
            seen[name]=digest
    assert seen==model['sdkFiles'],'SDK selection does not cover recipe'
    output=args.output.resolve()
    assert not output.exists(),'SDK restore destination exists'
    output.mkdir(parents=True)
    for row in model['packages']:
        extract_selected(child(package,row['archive']),row['selectedFiles'],output,row)
        print('restored package:',row['name'],len(row['selectedFiles']),flush=True)
    actual={p.relative_to(output).as_posix():sha(p) for p in output.rglob('*') if p.is_file()}
    assert actual==model['sdkFiles'],'restored SDK inventory differs'
    save(output.with_name(output.name+'-restoration.json'),dict(passed=True,
        sdkPackageRecipeSha256=sha(descriptor),nativeRecipeSha256=model['nativeRecipeSha256'],files=len(actual),
        packages=len(model['packages']),bytes=sum(p.stat().st_size for p in output.rglob('*') if p.is_file()),
        installedSdkRead=False,localDatabaseRead=False,packageScriptsExecuted=False,networkUsed=False,
        signatureValidationPerformed=False,sourceCorrespondenceComplete=False,licenseApproval=False,fullAuditComplete=False))


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    if sys.version_info<(3,14):raise SystemExit('Python 3.14+ with stdlib zstd is required')
    parser=argparse.ArgumentParser(description=__doc__)
    commands=parser.add_subparsers(dest='mode',required=True)
    for mode in ('capture','restore'):
        command=commands.add_parser(mode)
        for name in (('packet','sdk-root','database','cache','output') if mode=='capture' else ('package','output')):
            command.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    capture(args) if args.mode=='capture' else restore(args)


if __name__=='__main__':main()
