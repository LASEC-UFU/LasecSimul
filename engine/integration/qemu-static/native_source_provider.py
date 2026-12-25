"""Private offline source provider: pinned Git archives plus a portable patch.
No source/patch bodies are approved for publication by this tool.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path,PurePosixPath
import shutil
import subprocess
import tarfile
import zipfile
from native_packet_sdk import packet,sha,save
from native_configured_recipe import validate as configured_inputs


def inventory(root):
    root=root.resolve()
    result={}
    for path in root.rglob('*'):
        relative=path.relative_to(root)
        if '.git' in relative.parts or '__pycache__' in relative.parts or path.suffix=='.pyc':
            continue
        if path.is_file():
            assert path.resolve().is_relative_to(root),'source link escapes root'
            value=hashlib.sha256()
            with path.open('rb') as stream:
                for chunk in iter(lambda:stream.read(1024*1024),b''):value.update(chunk)
            result[relative.as_posix()]=value.hexdigest()
    return result


def environment():
    result=dict(os.environ)
    result.update(GIT_NO_LAZY_FETCH='1',GIT_OPTIONAL_LOCKS='0',GIT_TERMINAL_PROMPT='0')
    return result


def run_git(arguments,cwd,stdout=None):
    command=['git','--no-optional-locks','-c','core.autocrlf=false','-c','core.safecrlf=false',
        *[item for protocol in ('','https.','http.','ssh.','git.','file.','ext.') for item in ('-c','protocol.'+protocol+'allow=never')],*arguments]
    return subprocess.run(command,cwd=cwd,env=environment(),stdout=stdout if stdout is not None else subprocess.PIPE,stderr=subprocess.PIPE)


def git_text(arguments,cwd):
    done=run_git(arguments,cwd)
    assert done.returncode==0,('Git operation failed',arguments,done.stderr.decode(errors='replace')[-600:])
    return done.stdout.decode('utf-8').strip()


def safe_path(root,name):
    posix=PurePosixPath(name)
    assert not posix.is_absolute() and '..' not in posix.parts and '\\' not in name and ':' not in name,'unsafe source archive path'
    target=(root/Path(*posix.parts)).resolve()
    assert target.is_relative_to(root.resolve()),'source archive escape'
    return target


def extract_archive(archive,root):
    root.mkdir(parents=True,exist_ok=True)
    with tarfile.open(archive,'r') as tar:
        for member in tar:
            target=safe_path(root,member.name)
            if member.isdir():
                target.mkdir(parents=True,exist_ok=True)
            elif member.issym():
                # Match the certified Windows checkout (core.symlinks=false).
                target.parent.mkdir(parents=True,exist_ok=True)
                target.write_bytes(member.linkname.encode('utf-8'))
            elif member.isfile():
                target.parent.mkdir(parents=True,exist_ok=True)
                with tar.extractfile(member) as source,target.open('wb') as output:
                    shutil.copyfileobj(source,output,1024*1024)
            else:
                raise AssertionError('unsupported source archive member type')


def capture(args):
    recipe=packet(args.packet.resolve())
    assert recipe['version']==8
    expected=configured_inputs(args.packet.resolve(),recipe)['inventory']
    reference=args.reference_source.resolve()
    assert inventory(reference)==expected,'reference source differs from certified inventory'
    repo=args.repository.resolve()
    out=args.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    payload=out/'payload'
    payload.mkdir()
    work=out.with_name(out.name+'-capture-work')
    work.mkdir(exist_ok=False)
    base,target=work/'base',work/'reference'
    base.mkdir();target.mkdir()
    inputs={str(p.resolve()):sha(p) for p in (Path(__file__),args.packet/'recipe.json')}
    repositories=[]
    for index,relative in enumerate(('.', 'subprojects/dtc','subprojects/keycodemapdb')):
        component=(repo/relative).resolve()
        assert Path(git_text(['rev-parse','--show-toplevel'],component)).resolve()==component,'component is not its own Git repository'
        commit=git_text(['rev-parse','HEAD'],component)
        tree=git_text(['rev-parse','HEAD^{tree}'],component)
        remotes=git_text(['remote','-v'],component)
        archive=payload/('base-%d.tar'%index)
        done=run_git(['archive','--format=tar','--output='+str(archive),commit],component)
        assert done.returncode==0,('Git archive failed without lazy fetching',relative,done.stderr.decode(errors='replace')[-600:])
        destination=base if relative=='.' else base/relative
        extract_archive(archive,destination)
        repositories.append(dict(path=relative,commit=commit,tree=tree,remotes=remotes,archive=archive.relative_to(out).as_posix(),archiveSha256=sha(archive),bytes=archive.stat().st_size))
        print('archived Git component:',relative,commit,flush=True)
    base_hashes=inventory(base)
    for name,digest in expected.items():
        source=reference/name
        assert sha(source)==digest,name
        destination=target/name
        destination.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(source,destination)
    assert inventory(target)==expected
    patch=payload/'changes.patch'
    with patch.open('wb') as stream:
        done=run_git(['diff','--no-index','--no-ext-diff','--no-textconv','--binary','--src-prefix=a/','--dst-prefix=b/','base','reference'],work,stdout=stream)
    assert done.returncode in (0,1),('source patch generation failed',done.stderr.decode(errors='replace')[-600:])
    changed=sorted(name for name in set(base_hashes)|set(expected) if base_hashes.get(name)!=expected.get(name))
    manifest=dict(schema=1,profile='frozen-arm-v8',nativeRecipeSha256=sha(args.packet/'recipe.json'),repositories=repositories,
        patch=dict(file=patch.relative_to(out).as_posix(),sha256=sha(patch),strip=2,bytes=patch.stat().st_size),
        baseFiles=base_hashes,expectedFiles=expected,changedFiles=changed,symlinks='regular-files',eol='preserve-bytes',
        gitLazyFetching=False,sourceBodiesPublished=False,fullAuditComplete=False)
    save(out/'source-recipe.json',manifest)
    (out/'source-recipe.sha256').write_text(sha(out/'source-recipe.json')+'\n')
    for name,digest in inputs.items():assert sha(name)==digest,name
    assert inventory(reference)==expected,'reference source changed during capture'
    save(out/'capture-report.json',dict(passed=True,inputs=inputs,sourceRecipeSha256=sha(out/'source-recipe.json'),
        repositories=repositories,baseFiles=len(base_hashes),targetFiles=len(expected),changedFiles=changed,
        patchSha256=sha(patch),patchBytes=patch.stat().st_size,referenceCopiedOnlyForPatchPreparation=True,
        restorePerformed=False,networkUsed=False,originalRepositoryModified=False,sourceBodiesPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,repositories=len(repositories),targetFiles=len(expected),changedFiles=len(changed),patchBytes=patch.stat().st_size)),flush=True)


def restore(args):
    package=args.package.resolve()
    descriptor=package/'source-recipe.json'
    assert sha(descriptor)==(package/'source-recipe.sha256').read_text().strip(),'source recipe fingerprint changed'
    model=json.loads(descriptor.read_text())
    assert model['schema']==1 and model['symlinks']=='regular-files' and model['eol']=='preserve-bytes'
    assert model['patch']['strip']==2
    assert not model['gitLazyFetching']
    # Verify all payloads before creating the destination or invoking Git.
    for component in model['repositories']:
        assert sha(safe_path(package,component['archive']))==component['archiveSha256'],'Git source archive fingerprint changed'
    patch=safe_path(package,model['patch']['file'])
    assert sha(patch)==model['patch']['sha256'],'source patch fingerprint changed'
    output=args.output.resolve()
    assert not output.exists(),'source restore output already exists'
    output.mkdir(parents=True)
    for component in model['repositories']:
        relative=component['path']
        destination=output if relative=='.' else safe_path(output,relative)
        extract_archive(safe_path(package,component['archive']),destination)
    assert inventory(output)==model['baseFiles'],'base source archive contents differ'
    done=run_git(['apply','--binary','--allow-empty','--whitespace=nowarn','-p2',str(patch)],output)
    assert done.returncode==0,('source patch application failed',done.stderr.decode(errors='replace')[-1000:])
    actual=inventory(output)
    assert actual==model['expectedFiles'],'restored source inventory differs'
    report=output.with_name(output.name+'-restoration.json')
    assert not report.exists()
    save(report,dict(passed=True,sourceRecipeSha256=sha(descriptor),sourceRecipe=str(descriptor),output=str(output),
        files=len(actual),inventorySha256=hashlib.sha256(json.dumps(actual,sort_keys=True,separators=(',',':')).encode()).hexdigest(),
        repositories=len(model['repositories']),patchSha256=sha(patch),sourceReferenceRead=False,originalGitRepositoryRead=False,
        networkUsed=False,sourceBodiesPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,restoredFiles=len(actual),report=str(report))),flush=True)


if __name__=='__main__':
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest='mode',required=True)
    capture_parser=sub.add_parser('capture')
    for name in ('repository','reference-source','packet','output'):
        capture_parser.add_argument('--'+name,type=Path,required=True)
    restore_parser=sub.add_parser('restore')
    for name in ('package','output'):
        restore_parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    capture(args) if args.mode=='capture' else restore(args)
