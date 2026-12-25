"""Verify source-package signatures, recipe bindings and offline Git exports.
No PKGBUILD, hooks, downloaded shell or package installation scripts are run.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path,PurePosixPath
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.parse
from native_packet_sdk import sha,save,child
from reobtain_sdk_sources import tar_mode
from native_sdk_packages import archive_name


def git_export(archive,entry,git,output):
    output.mkdir(parents=True,exist_ok=False)
    repository=output/'repository.git';repository.mkdir()
    (repository/'objects').mkdir();(repository/'refs').mkdir()
    prefix=entry['member'].rstrip('/')+'/'
    copied={}
    with tarfile.open(archive,tar_mode(archive)) as stream:
        for member in stream:
            name=archive_name(member.name)
            if not name.startswith(prefix):continue
            relative=name[len(prefix):]
            selected=relative in ('HEAD','packed-refs','shallow') or relative.startswith(('objects/','refs/'))
            if not selected or member.isdir():continue
            assert member.isfile(),'Git repository input is not a regular file'
            assert relative not in ('objects/info/alternates','objects/info/http-alternates'),'Git repository depends on external object storage'
            target=child(repository,relative)
            assert not target.exists()
            target.parent.mkdir(parents=True,exist_ok=True)
            with stream.extractfile(member) as source,target.open('wb') as destination:shutil.copyfileobj(source,destination)
            copied[relative]=sha(target)
    assert 'HEAD' in copied and any(name.startswith('objects/') for name in copied),'Git source repository absent'
    (repository/'config').write_text('[core]\nrepositoryformatversion = 0\nbare = true\n',encoding='ascii')
    location=entry['source'].split('::',1)[-1]
    fragment=dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(location).fragment))
    assert set(fragment)<= {'commit','tag','branch'},'unsupported Git source fragment'
    assert len(fragment)<=1
    ref=next(iter(fragment.values())) if fragment else 'HEAD'
    assert ref and not ref.startswith('-') and '\x00' not in ref
    env=dict(os.environ)
    for key in list(env):
        if key.startswith('GIT_'):env.pop(key)
    env.update(GIT_CONFIG_NOSYSTEM='1',GIT_CONFIG_GLOBAL=os.devnull,GIT_NO_LAZY_FETCH='1',
        GIT_TERMINAL_PROMPT='0',GIT_OPTIONAL_LOCKS='0')
    command=[str(git.resolve()),'--no-optional-locks','-c','protocol.allow=never','-c','core.abbrev=no',
        '--git-dir='+str(repository)]
    records=[]
    def run(label,args,stdout=None):
        done=subprocess.run(command+args,env=env,cwd=output,
            stdout=stdout if stdout is not None else subprocess.PIPE,stderr=subprocess.PIPE)
        (output/(label+'.stderr')).write_bytes(done.stderr)
        records.append(dict(name=label,command=command+args,returncode=done.returncode,
            stderrSha256=sha(output/(label+'.stderr'))))
        assert done.returncode==0,('offline Git source validation failed',label)
        return done
    commit=run('commit',['rev-parse','--verify','--end-of-options',ref+'^{commit}']).stdout.decode().strip()
    assert re.fullmatch('[0-9a-f]{40}',commit),'unexpected Git commit identifier'
    tree=run('tree',['ls-tree','-r',commit]).stdout
    gitlinks=[]
    for line in tree.decode('utf-8').splitlines():
        if line.startswith('160000 '):gitlinks.append(line.split('\t',1)[1])
    export=output/'source-export.tar'
    with export.open('wb') as handle:run('archive',['archive','--format=tar',commit],stdout=handle)
    algorithms={'sha256'}|{row['algorithm'] for row in entry['checks'] if not row.get('skipped')}
    hashes={name:hashlib.new(name) for name in algorithms}
    with export.open('rb') as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b''):
            for value in hashes.values():value.update(chunk)
    digests={name:value.hexdigest() for name,value in hashes.items()}
    checks=[dict(algorithm=row['algorithm'],expected=row['expected'],actual=digests[row['algorithm']],
        matched=digests[row['algorithm']]==row['expected'].lower()) for row in entry['checks'] if not row.get('skipped')]
    for name,digest in copied.items():assert sha(child(repository,name))==digest,name
    fixed_reference=bool(fragment) and next(iter(fragment)) in ('commit','tag')
    complete=not gitlinks and all(row['matched'] for row in checks) and (fixed_reference or bool(checks))
    result=dict(passed=complete,source=entry['source'],commit=commit,declaredReference=fragment,
        exportSha256=sha(export),checks=checks,gitlinks=gitlinks,commands=records,
        sourceObjectFiles=len(copied),sourceObjectInventorySha256=hashlib.sha256(json.dumps(copied,sort_keys=True).encode()).hexdigest(),
        cleanOwnedGitConfig=True,downloadedConfigAndHooksUsed=False,networkUsed=False,
        currentTreeExported=True,fullHistoryProved=False)
    save(output/'report.json',result)
    return result


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('sources','git','gpg','gpgv','keyring','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    sources=args.sources.resolve()
    retrieval=json.loads((sources/'report.json').read_text())
    assert retrieval['passed'] and retrieval['retrievedSources']==retrieval['requestedSources']
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),sources/'report.json',args.git,
        Path(__file__).with_name('native_sdk_signatures.py'),Path(__file__).with_name('reobtain_sdk_sources.py'))}
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    command=[sys.executable,'-B',str(Path(__file__).with_name('native_sdk_signatures.py')),
        '--package',str(sources),'--gpg',str(args.gpg.resolve()),'--gpgv',str(args.gpgv.resolve()),
        '--keyring',str(args.keyring.resolve()),'--output',str(output/'signatures')]
    with (output/'signature-verification.log').open('wb') as stream:
        done=subprocess.run(command,stdout=stream,stderr=subprocess.STDOUT)
    assert done.returncode==0,'source package signature validation failed'
    signature=json.loads((output/'signatures/report.json').read_text())
    assert signature['passed'] and signature['verifiedPackages']==retrieval['requestedSources']
    rows=[]
    unresolved=[]
    for index,row in enumerate(retrieval['sourcePackages']):
        archive_name_local=Path(urllib.parse.urlsplit(row['archive']['url']).path).name
        archive=child(sources,'payload/'+archive_name_local)
        assert sha(archive)==row['archive']['sha256']
        evidence_file=child(sources,row['sourceInventory'])
        assert sha(evidence_file)==row['sourceInventorySha256']
        evidence=json.loads(evidence_file.read_text())
        assert evidence['recipeSha256']==row['recipeSha256']
        vcs=[]
        issues=[]
        for entry_index,entry in enumerate(evidence['declaredInputs']):
            location=entry['source'].split('::',1)[-1]
            if location.startswith(('git+','git://')):
                try:
                    result=git_export(archive,entry,args.git,output/('git-%02d-%02d'%(index,entry_index)))
                    vcs.append(result)
                    if not result['passed']:issues.append(dict(source=entry['source'],reason='Git export check or submodule closure incomplete'))
                except Exception as error:issues.append(dict(source=entry['source'],reason=str(error)))
            else:
                if not entry['present']:issues.append(dict(source=entry['source'],reason='source input absent'))
                for check in entry['checks']:
                    if not check.get('skipped') and not check['matched']:issues.append(dict(source=entry['source'],reason='source checksum mismatch'))
                if any(location.startswith(prefix) for prefix in ('hg+','svn+','bzr+')):
                    issues.append(dict(source=entry['source'],reason='VCS type not verified'))
        rows.append(dict(base=row['base'],version=row['version'],binaries=row['binaries'],recipeSha256=row['recipeSha256'],
            archiveSha256=sha(archive),declaredInputs=len(evidence['declaredInputs']),
            skippedChecksums=sum(check.get('skipped',False) for entry in evidence['declaredInputs'] for check in entry['checks']),
            vcsExports=vcs,issues=issues,passed=not issues))
        unresolved.extend(dict(base=row['base'],**issue) for issue in issues)
        print('source inputs checked:',row['base'],'issues',len(issues),flush=True)
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(output/'report.json',dict(passed=not unresolved,inputs=inputs,binaryPackages=retrieval['binaryPackages'],
        sourcePackages=len(rows),packages=rows,unresolved=unresolved,
        sourceSignaturesVerified=signature['verifiedPackages'],signatureReportSha256=sha(output/'signatures/report.json'),
        recipesExecuted=False,downloadedHooksExecuted=False,gitLazyFetching=False,
        externalTrustAnchorEstablished=False,sourceCorrespondenceComplete=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=not unresolved,sourcePackages=len(rows),unresolved=len(unresolved))))
    if unresolved:raise SystemExit(1)


if __name__=='__main__':main()
