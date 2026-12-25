"""Exercise source restoration with small owned fixtures, never third-party bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
from native_packet_sdk import save,sha
from native_source_provider import extract_archive


def main():
    assert __debug__, 'verification requires Python without -O'
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    root=args.output.resolve()
    root.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('native_source_provider.py')
    before={str(p):sha(p) for p in (tool,Path(__file__))}
    rows=[]

    def fixture(label):
        package=root/label/'package'
        package.mkdir(parents=True)
        with tarfile.open(package/'base.tar','w') as tar:
            member=tarfile.TarInfo('hello.txt')
            body=b'old\n'
            member.size=len(body)
            tar.addfile(member,io.BytesIO(body))
        patch=b'diff --git a/base/hello.txt b/reference/hello.txt\n--- a/base/hello.txt\n+++ b/reference/hello.txt\n@@ -1 +1 @@\n-old\n+new\n'
        (package/'changes.patch').write_bytes(patch)
        model=dict(schema=1,symlinks='regular-files',eol='preserve-bytes',gitLazyFetching=False,
            repositories=[dict(path='.',archive='base.tar',archiveSha256=sha(package/'base.tar'))],
            patch=dict(file='changes.patch',sha256=sha(package/'changes.patch'),strip=2),
            baseFiles={'hello.txt':hashlib.sha256(b'old\n').hexdigest()},
            expectedFiles={'hello.txt':hashlib.sha256(b'new\n').hexdigest()})
        return package,model

    cases=('valid','descriptor','archive','patch','wrong-target','existing-output','optimized-python')
    for label in cases:
        package,model=fixture(label)
        if label=='wrong-target': model['expectedFiles']['hello.txt']='0'*64
        save(package/'source-recipe.json',model)
        (package/'source-recipe.sha256').write_text(sha(package/'source-recipe.json')+'\n')
        if label=='descriptor':
            with (package/'source-recipe.json').open('ab') as stream:stream.write(b' ')
        if label in ('archive','patch'):
            file=package/('base.tar' if label=='archive' else 'changes.patch')
            with file.open('ab') as stream:stream.write(b'corrupt')
        output=package.parent/'restored'
        if label=='existing-output':
            output.mkdir()
            (output/'sentinel').write_bytes(b'keep')
        command=[sys.executable,'-B']+(['-O'] if label=='optimized-python' else [])
        done=subprocess.run(command+[str(tool),'restore','--package',str(package),'--output',str(output)],capture_output=True)
        (package.parent/'result.log').write_bytes(done.stdout+done.stderr)
        success=label=='valid'
        assert (done.returncode==0)==success,label
        if success:
            assert (output/'hello.txt').read_bytes()==b'new\n'
        elif label=='existing-output':
            assert (output/'sentinel').read_bytes()==b'keep'
            assert len(list(output.iterdir()))==1
        elif label in ('descriptor','archive','patch','optimized-python'):
            assert not output.exists(),label
        rows.append(dict(case=label,passed=True,returncode=done.returncode,
            outputExists=output.exists(),logSha256=sha(package.parent/'result.log')))

    for label,kind,name in (('traversal',tarfile.REGTYPE,'../escape'),('hardlink',tarfile.LNKTYPE,'link')):
        archive=root/(label+'.tar')
        with tarfile.open(archive,'w') as tar:
            member=tarfile.TarInfo(name)
            member.type=kind
            member.linkname='hello.txt' if kind==tarfile.LNKTYPE else ''
            tar.addfile(member,io.BytesIO(b''))
        try:extract_archive(archive,root/(label+'-output'))
        except AssertionError:pass
        else:raise AssertionError(label+' accepted')
        assert not (root/'escape').exists()
        rows.append(dict(case=label,passed=True))

    archive=root/'symlink.tar'
    with tarfile.open(archive,'w') as tar:
        member=tarfile.TarInfo('link')
        member.type=tarfile.SYMTYPE
        member.linkname='../relative-target'
        tar.addfile(member)
    extract_archive(archive,root/'symlink-output')
    link=root/'symlink-output/link'
    assert not link.is_symlink() and link.read_bytes()==b'../relative-target'
    rows.append(dict(case='symlink-as-regular-file',passed=True))
    for path,digest in before.items():assert sha(path)==digest
    save(root/'report.json',dict(passed=True,checks=rows,inputs=before,
        thirdPartyFixturesUsed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,checks=len(rows))))


if __name__=='__main__':main()
