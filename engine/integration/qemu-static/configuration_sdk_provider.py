"""Provision the ARM configuration environment with explicit package/local inputs.
Private runtime copies are not corresponding-source or distribution approval.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
from native_packet_sdk import packet,sha,save,child
from native_sdk_packages import db_fields,archive_name,inspect_archive,resolved_member

PREFIXES=('ucrt64/bin/','ucrt64/include/','ucrt64/lib/','ucrt64/share/pkgconfig/','ucrt64/x86_64-w64-mingw32/bin/',
    'usr/bin/','usr/lib/','usr/share/misc/','usr/share/terminfo/')
SEEDS=('mingw-w64-ucrt-x86_64-ninja','mingw-w64-ucrt-x86_64-pkgconf',
    'mingw-w64-ucrt-x86_64-python','bash','coreutils','grep','sed','gawk',
    'diffutils','findutils','file','make','msys2-runtime')


def inventory(root):
    return {p.relative_to(root).as_posix():sha(p) for p in root.rglob('*') if p.is_file()}


def capture(args):
    native=packet(args.packet.resolve())
    assert native['version']==8
    root=args.msys_root.resolve()
    database=root/'var/lib/pacman/local'
    cache=root/'var/cache/pacman/pkg'
    records={}
    for directory in database.iterdir():
        if (directory/'desc').is_file():
            fields=db_fields(directory/'desc')
            records[fields['NAME'][0]]=(directory,fields)
    provides={re.split('[<>=]',value)[0]:name for name,(_,fields) in records.items() for value in fields.get('PROVIDES',[])}
    old=json.loads((args.compiler_package/'sdk-packages.json').read_text())
    assert old['nativeRecipeSha256']==sha(args.packet/'recipe.json')
    pending=[row['name'] for row in old['packages']]+list(SEEDS)
    selected={}
    while pending:
        name=re.split('[<>=]',pending.pop())[0]
        name=name if name in records else provides.get(name,name)
        assert name in records,('installed dependency absent',name)
        if name in selected:continue
        selected[name]=records[name]
        pending.extend(records[name][1].get('DEPENDS',[]))
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    (output/'payload').mkdir()
    tools=(Path(__file__).resolve(),Path(__file__).with_name('native_sdk_packages.py'),args.packet/'recipe.json')
    inputs={str(path.resolve()):sha(path) for path in tools}
    all_files={}
    local={}
    packages=[]
    for name,(directory,fields) in sorted(selected.items()):
        for basename in ('desc','files'):
            inputs[str(directory/basename)]=sha(directory/basename)
        names=[name for name in db_fields(directory/'files').get('FILES',[])
            if name.startswith(PREFIXES) and not name.endswith('/') and not name.endswith('.pyc')]
        wanted={}
        for relative in names:
            path=child(root,relative)
            assert path.is_file(),('installed configuration input absent',relative)
            assert relative not in all_files,('ambiguous configuration ownership',relative)
            wanted[relative]=sha(path)
        version,arch=fields['VERSION'][0],fields['ARCH'][0]
        filename=name+'-'+version+'-'+arch+'.pkg.tar.zst'
        archive=cache/filename
        spec=dict(name=name,version=version,architecture=arch,selectedFiles=wanted,
            databaseSha256={basename:sha(directory/basename) for basename in ('desc','files')})
        if archive.is_file():
            dest=output/'payload'/filename
            shutil.copy2(archive,dest)
            signature=archive.with_name(archive.name+'.sig')
            assert signature.is_file(),('cached signature absent',filename)
            shutil.copy2(signature,dest.with_name(dest.name+'.sig'))
            members,info,info_sha=inspect_archive(dest)
            assert info['pkgname']==[name] and info['pkgver']==[version] and info['arch']==[arch]
            archived={}
            exceptions={}
            for relative,digest in wanted.items():
                try:resolved_member(members,relative)
                except AssertionError:exceptions[relative]=digest
                else:archived[relative]=digest
            spec.update(archive='payload/'+filename,archiveSha256=sha(dest),signatureSha256=sha(signature),
                pkginfoSha256=info_sha,archivedFiles=archived,localAliasExceptions=exceptions,source='cached-package')
            local.update(exceptions)
        else:
            spec.update(source='installed-files-no-cached-archive')
            local.update(wanted)
        all_files.update(wanted)
        packages.append(spec)
        print('configuration package:',name,len(wanted),spec['source'],flush=True)
    for relative,digest in native['sdkFiles'].items():
        assert all_files['ucrt64/'+relative]==digest,('compiler SDK identity differs',relative)
    local_tar=output/'payload/local-runtime.tar'
    with tarfile.open(local_tar,'w') as stream:
        for relative,digest in sorted(local.items()):
            source=child(root,relative)
            assert sha(source)==digest
            # Cygwin symlink placeholders could retain an absolute installation path.
            with source.open('rb') as handle:
                assert handle.read(10)!=b'!<symlink>','unresolved MSYS symlink placeholder'
            entry=tarfile.TarInfo(relative)
            entry.size=source.stat().st_size
            entry.mtime=int(source.stat().st_mtime)
            with source.open('rb') as handle:stream.addfile(entry,handle)
    for relative,digest in all_files.items():assert sha(child(root,relative))==digest,relative
    for filename,digest in inputs.items():assert sha(filename)==digest,filename
    manifest=dict(schema=1,nativeRecipeSha256=sha(args.packet/'recipe.json'),prefixes=PREFIXES,
        excludedPythonBytecode=True,packages=packages,files=all_files,localFiles=local,
        localArchive='payload/local-runtime.tar',localArchiveSha256=sha(local_tar),
        allRuntimePackagesReobtainable=False,sourceCorrespondenceComplete=False,fullAuditComplete=False)
    save(output/'configuration-sdk.json',manifest)
    (output/'configuration-sdk.sha256').write_text(sha(output/'configuration-sdk.json')+'\n')
    signatures=dict(schema=1,packages=[{key:row[key] for key in ('name','version','archive','archiveSha256','signatureSha256')}
        for row in packages if row['source']=='cached-package'])
    save(output/'sdk-packages.json',signatures)
    (output/'sdk-packages.sha256').write_text(sha(output/'sdk-packages.json')+'\n')
    save(output/'capture-report.json',dict(passed=True,inputs=inputs,configurationSdkSha256=sha(output/'configuration-sdk.json'),
        packages=len(packages),cachedArchives=len(signatures['packages']),files=len(all_files),localFiles=len(local),
        originalSdkUnchanged=True,networkUsed=False,sourceCorrespondenceComplete=False,fullAuditComplete=False))


def extract_package(archive,selected,output):
    members,_,_=inspect_archive(archive)
    targets={}
    for name,digest in selected.items():
        target=resolved_member(members,name)
        targets.setdefault(target,[]).append((name,digest))
    completed=set()
    with tarfile.open(archive,'r|zst') as stream:
        for entry in stream:
            name=archive_name(entry.name)
            if name not in targets:continue
            assert entry.isfile()
            handles=[]
            try:
                for target,digest in targets[name]:
                    path=child(output,target)
                    assert not path.exists()
                    path.parent.mkdir(parents=True,exist_ok=True)
                    handles.append((target,digest,path.open('wb')))
                value=hashlib.sha256()
                with stream.extractfile(entry) as source:
                    for chunk in iter(lambda:source.read(1024*1024),b''):
                        value.update(chunk)
                        for _,_,handle in handles:handle.write(chunk)
            finally:
                for _,_,handle in handles:handle.close()
            for target,digest,_ in handles:
                assert value.hexdigest()==digest,('configuration SDK package bytes differ',target)
                completed.add(target)
    assert completed==set(selected)


def restore(args):
    package=args.package.resolve()
    descriptor=package/'configuration-sdk.json'
    assert sha(descriptor)==(package/'configuration-sdk.sha256').read_text().strip(),'configuration SDK descriptor changed'
    model=json.loads(descriptor.read_text())
    assert model['schema'] in (1,2)
    if model['schema']==2:
        assert model['localFiles']=={} and 'localArchive' not in model and 'localArchiveSha256' not in model
        assert all(row['source']=='cached-package' and row['archivedFiles']==row['selectedFiles'] for row in model['packages'])
    output=args.output.resolve()
    assert not output.exists(),'configuration SDK destination exists'
    for name in model['files']:child(output,name)
    if model['schema']==1:
        assert sha(child(package,model['localArchive']))==model['localArchiveSha256'],'local runtime archive changed'
    declared={}
    for row in model['packages']:
        for name,digest in row['selectedFiles'].items():
            assert name not in declared
            declared[name]=digest
        if row['source']=='cached-package':
            archive=child(package,row['archive'])
            assert sha(archive)==row['archiveSha256'],'configuration package archive changed'
            assert sha(archive.with_name(archive.name+'.sig'))==row['signatureSha256'],'configuration signature changed'
    assert declared==model['files']
    signature_output=output.with_name(output.name+'-signatures')
    command=[sys.executable,'-B',str(Path(__file__).with_name('native_sdk_signatures.py')),
        '--package',str(package),'--gpg',str(args.gpg.resolve()),'--gpgv',str(args.gpgv.resolve()),
        '--keyring',str(args.keyring.resolve()),'--output',str(signature_output)]
    done=subprocess.run(command,capture_output=True)
    assert done.returncode==0,'cached configuration package signature validation failed'
    signature_report=signature_output/'report.json'
    signature=json.loads(signature_report.read_text())
    cached=[row for row in model['packages'] if row['source']=='cached-package']
    expected={(row['name'],row['version'],row['archiveSha256'],row['signatureSha256']) for row in cached}
    actual={(row['name'],row['version'],row['archiveSha256'],row['signatureSha256']) for row in signature['packages']}
    assert signature['passed'] and expected==actual
    output.mkdir(parents=True)
    for row in cached:extract_package(child(package,row['archive']),row['archivedFiles'],output)
    if model['schema']==1:
        with tarfile.open(child(package,model['localArchive']),'r') as stream:
            completed=set()
            for entry in stream:
                name=archive_name(entry.name)
                assert entry.isfile() and name in model['localFiles'] and name not in completed
                destination=child(output,name)
                assert not destination.exists()
                destination.parent.mkdir(parents=True,exist_ok=True)
                with stream.extractfile(entry) as source,destination.open('wb') as target:shutil.copyfileobj(source,target)
                assert sha(destination)==model['localFiles'][name],name
                completed.add(name)
            assert completed==set(model['localFiles'])
    assert inventory(output)==model['files'],'configuration SDK inventory differs'
    save(output.with_name(output.name+'-restoration.json'),dict(passed=True,configurationSdkSha256=sha(descriptor),
        files=len(model['files']),packages=len(model['packages']),cachedArchives=len(cached),localFiles=len(model['localFiles']),
        signatureReportSha256=sha(signature_report),installedSdkRead=False,networkUsed=False,
        signatureValidationAgainstSuppliedKeyring=True,externalTrustAnchorEstablished=False,
        allRuntimePackagesReobtainable=model.get('allRuntimePackagesReobtainable',False),sourceCorrespondenceComplete=False,fullAuditComplete=False))


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    if sys.version_info<(3,14):raise SystemExit('Python 3.14+ with stdlib zstd is required')
    parser=argparse.ArgumentParser(description=__doc__)
    modes=parser.add_subparsers(dest='mode',required=True)
    for mode in ('capture','restore'):
        command=modes.add_parser(mode)
        names=('packet','compiler-package','msys-root','output') if mode=='capture' else ('package','gpg','gpgv','keyring','output')
        for name in names:command.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    capture(args) if args.mode=='capture' else restore(args)


if __name__=='__main__':main()
