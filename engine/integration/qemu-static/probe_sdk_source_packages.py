"""Test recipe binding and source input checks with owned tar fixtures.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tarfile
from unittest.mock import patch
from native_packet_sdk import sha,save
from reobtain_sdk_sources import source_inventory,download
from verify_sdk_source_packages import git_export


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--git',type=Path,required=True)
    args=parser.parse_args()
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('reobtain_sdk_sources.py')
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),tool,args.git,tool.with_name('verify_sdk_source_packages.py'))}
    recipe=b'pkgname=owned\npkgver=1\npkgrel=1\n'
    body=b'owned source fixture\n'
    rows=[]
    cases=('valid','wrong-recipe','wrong-source','missing-source','missing-srcinfo','array-length','archive-escape','vcs-unproved')
    for label in cases:
        archive=output/(label+'.tar.gz')
        info=('pkgbase = owned\npkgver = 1\npkgrel = 1\nsource = owned.txt\nsha256sums = '+hashlib.sha256(body).hexdigest()+'\n').encode()
        if label=='array-length':info+=b'sha256sums = extra\n'
        if label=='vcs-unproved':info=b'pkgbase = owned\nsource = checkout::git+https://example.invalid/repo#commit=owned\nsha256sums = SKIP\n'
        with tarfile.open(archive,'w:gz') as stream:
            files=[('owned/PKGBUILD',recipe)]
            if label!='missing-srcinfo':files.append(('owned/.SRCINFO',info))
            if label not in ('missing-source','vcs-unproved'):
                files.append(('owned/owned.txt',b'changed\n' if label=='wrong-source' else body))
            if label=='archive-escape':files.append(('../escape',b'no\n'))
            for name,content in files:
                member=tarfile.TarInfo(name);member.size=len(content)
                stream.addfile(member,io.BytesIO(content))
            if label=='vcs-unproved':
                member=tarfile.TarInfo('owned/checkout');member.type=tarfile.DIRTYPE
                stream.addfile(member)
        expected='0'*64 if label=='wrong-recipe' else hashlib.sha256(recipe).hexdigest()
        rejected=label in ('wrong-recipe','missing-srcinfo','array-length','archive-escape')
        try:result=source_inventory(archive,expected)
        except AssertionError:
            assert rejected,label
            result=dict(rejected=True)
        else:
            assert not rejected,label
            if label in ('wrong-source','missing-source'):
                assert result['gaps'] and not result['allDeclaredNonSkipChecksumsMatched']
            else:assert not result['gaps'] and result['allDeclaredNonSkipChecksumsMatched']
            if label=='vcs-unproved':
                assert result['declaredInputs'][0]['vcsCommitClosureProved'] is False
                assert not result['sourceCorrespondenceComplete']
        save(output/(label+'.json'),result)
        assert not (output.parent/'escape').exists()
        rows.append(dict(case=label,passed=True,archiveSha256=sha(archive),resultSha256=sha(output/(label+'.json'))))
    for size in (17,1048593):
        data=b'x'*size
        class Response(io.BytesIO):
            url='https://repo.msys2.org/owned-fixture'
            status=200
            headers={}
        target=output/('buffered-%d.bin'%size)
        with patch('reobtain_sdk_sources.urllib.request.urlopen',return_value=Response(data)):
            result=download(Response.url,target,2*1024*1024)
        assert result['sha256']==sha(target)==hashlib.sha256(data).hexdigest()
        rows.append(dict(case='closed-download-hash-'+str(size),passed=True,sha256=sha(target)))

    work=output/'owned-git-work';work.mkdir()
    env=dict(os.environ)
    env.update(GIT_CONFIG_NOSYSTEM='1',GIT_CONFIG_GLOBAL=os.devnull,GIT_AUTHOR_DATE='2026-01-01T00:00:00Z',GIT_COMMITTER_DATE='2026-01-01T00:00:00Z')
    def git(*arguments):
        done=subprocess.run([str(args.git.resolve()),'-C',str(work),'-c','core.autocrlf=false',
            '-c','user.name=Owned fixture','-c','user.email=owned@example.invalid','-c','commit.gpgSign=false',*arguments],
            env=env,capture_output=True)
        assert done.returncode==0,arguments
        return done.stdout
    git('init','--quiet')
    (work/'owned.txt').write_text('$Format:%h$\n',encoding='ascii')
    (work/'.gitattributes').write_text('owned.txt export-subst\n',encoding='ascii')
    git('add','owned.txt','.gitattributes');git('commit','--quiet','-m','Owned fixture')
    commit=git('rev-parse','HEAD').decode().strip()
    branch=git('symbolic-ref','--short','HEAD').decode().strip()
    git('pack-refs','--all','--prune')
    def fixture_archive(label,alternates=False):
        archive=output/(label+'.tar.gz')
        with tarfile.open(archive,'w:gz') as stream:
            for path in (work/'.git').rglob('*'):
                relative=path.relative_to(work/'.git').as_posix()
                if not path.is_file() or not (relative in ('HEAD','packed-refs') or relative.startswith(('objects/','refs/'))):continue
                content=path.read_bytes();entry=tarfile.TarInfo('owned/checkout/'+relative);entry.size=len(content)
                stream.addfile(entry,io.BytesIO(content))
            files=[('config',b'[core]\nbare=true\n# UNTRUSTED CONFIG\n'),('hooks/owned-hook',b'UNTRUSTED HOOK\n')]
            if alternates:files.append(('objects/info/alternates',b'/must-not-read\n'))
            for relative,content in files:
                entry=tarfile.TarInfo('owned/checkout/'+relative);entry.size=len(content);stream.addfile(entry,io.BytesIO(content))
        return archive
    expected=hashlib.sha256(git('-c','core.abbrev=no','archive','--format=tar',commit)).hexdigest()
    for label in ('git-valid','git-wrong-checksum','git-alternates','git-unfixed-branch'):
        archive=fixture_archive(label,label=='git-alternates')
        source='checkout::git+https://example.invalid/owned#'+('branch='+branch if label=='git-unfixed-branch' else 'commit='+commit)
        entry=dict(member='owned/checkout',source=source,checks=[] if label=='git-unfixed-branch' else
            [dict(algorithm='sha256',expected='0'*64 if label=='git-wrong-checksum' else expected)])
        try:result=git_export(archive,entry,args.git,output/label)
        except AssertionError:assert label=='git-alternates'
        else:
            assert result['passed']==(label=='git-valid'),label
            assert not (output/label/'repository.git/hooks').exists()
            assert 'UNTRUSTED' not in (output/label/'repository.git/config').read_text()
        rows.append(dict(case=label,passed=True))
    git('update-index','--add','--cacheinfo','160000,'+commit+',child')
    git('commit','--quiet','-m','Owned gitlink fixture');git('pack-refs','--all','--prune')
    commit=git('rev-parse','HEAD').decode().strip()
    expected=hashlib.sha256(git('-c','core.abbrev=no','archive','--format=tar',commit)).hexdigest()
    entry=dict(member='owned/checkout',source='checkout::git://example.invalid/owned#commit='+commit,
        checks=[dict(algorithm='sha256',expected=expected)])
    result=git_export(fixture_archive('gitlink'),entry,args.git,output/'gitlink')
    assert not result['passed'] and result['gitlinks']==['child']
    rows.append(dict(case='gitlink-incomplete-source',passed=True))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(output/'report.json',dict(passed=True,inputs=inputs,cases=rows,
        thirdPartyFixturesUsed=False,recipesExecuted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,controls=len(rows))))


if __name__=='__main__':main()
