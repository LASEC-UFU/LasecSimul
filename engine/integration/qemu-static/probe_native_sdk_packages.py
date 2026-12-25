"""Exercise package SDK restoration using owned compressed fixtures.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
from native_packet_sdk import save,sha
from native_sdk_packages import inspect_archive


def main():
    assert __debug__ and sys.version_info>=(3,14)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    root=args.output.resolve()
    root.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('native_sdk_packages.py')
    inputs={str(path.resolve()):sha(path) for path in (tool,Path(__file__))}
    cases=('valid','descriptor','archive','selection','duplicate','escape','wrong-bytes',
        'existing-output','optimized-python','archive-escape','link-cycle','metadata')
    rows=[]
    for label in cases:
        case=root/label
        package=case/'package'
        package.mkdir(parents=True)
        archive=package/'owned.pkg.tar.zst'
        body=b'/* owned SDK fixture */\n'
        with tarfile.open(archive,'w:zst') as stream:
            for name,content in (('.PKGINFO',b'pkgname = owned\npkgver = 1-1\narch = any\nlicense = MIT\n'),
                ('ucrt64/include/owned.h',body)):
                entry=tarfile.TarInfo(name)
                entry.size=len(content)
                stream.addfile(entry,io.BytesIO(content))
            hard=tarfile.TarInfo('ucrt64/include/hard.h')
            hard.type=tarfile.LNKTYPE
            hard.linkname='ucrt64/include/owned.h'
            stream.addfile(hard)
            link=tarfile.TarInfo('ucrt64/include/link.h')
            link.type=tarfile.SYMTYPE
            link.linkname='owned.h'
            stream.addfile(link)
        _,info,info_sha=inspect_archive(archive)
        selected={'include/'+name:hashlib.sha256(body).hexdigest() for name in ('owned.h','hard.h','link.h')}
        row=dict(archive=archive.name,archiveSha256=sha(archive),name='owned',
            selectedFiles=dict(selected),pkginfo=info,pkginfoSha256=info_sha)
        model=dict(schema=1,nativeRecipeSha256='0'*64,sdkFiles=dict(selected),packages=[row],packageScriptsExecuted=False)
        if label=='selection':model['sdkFiles']['include/absent.h']='0'*64
        elif label=='duplicate':model['packages'].append(dict(row))
        elif label=='escape':
            model['sdkFiles']={'../escape':'0'*64}
            row['selectedFiles']=dict(model['sdkFiles'])
        elif label=='wrong-bytes':
            row['selectedFiles']['include/owned.h']='0'*64
            model['sdkFiles']=dict(row['selectedFiles'])
        elif label=='metadata':row['pkginfoSha256']='0'*64
        elif label in ('archive-escape','link-cycle'):
            # Rebuild a deliberately hostile archive without extraction.
            with tarfile.open(archive,'w:zst') as stream:
                data=b'pkgname = owned\npkgver = 1-1\narch = any\nlicense = MIT\n'
                entry=tarfile.TarInfo('.PKGINFO');entry.size=len(data)
                stream.addfile(entry,io.BytesIO(data))
                if label=='archive-escape':
                    entry=tarfile.TarInfo('../escape');stream.addfile(entry,io.BytesIO(b''))
                else:
                    for name,target in (('owned.h','link.h'),('link.h','owned.h')):
                        entry=tarfile.TarInfo('ucrt64/include/'+name)
                        entry.type=tarfile.SYMTYPE;entry.linkname=target
                        stream.addfile(entry)
            row['archiveSha256']=sha(archive)
        save(package/'sdk-packages.json',model)
        (package/'sdk-packages.sha256').write_text(sha(package/'sdk-packages.json')+'\n')
        if label=='descriptor':
            with (package/'sdk-packages.json').open('ab') as stream:stream.write(b' ')
        elif label=='archive':
            with archive.open('ab') as stream:stream.write(b'corrupt')
        output=case/'sdk'
        if label=='existing-output':
            output.mkdir();(output/'sentinel').write_bytes(b'keep')
        command=[sys.executable,'-B']+(['-O'] if label=='optimized-python' else [])
        done=subprocess.run(command+[str(tool),'restore','--package',str(package),'--output',str(output)],capture_output=True)
        (case/'result.log').write_bytes(done.stdout+done.stderr)
        assert (done.returncode==0)==(label=='valid'),label
        before_output=label in ('descriptor','archive','selection','duplicate','escape','optimized-python')
        if before_output:assert not output.exists(),label
        if label=='valid':
            for name in selected:
                path=output/name
                assert not path.is_symlink() and path.read_bytes()==body
        if label=='existing-output':assert (output/'sentinel').read_bytes()==b'keep'
        assert not (case/'escape').exists(),label
        rows.append(dict(case=label,passed=True,returncode=done.returncode,
            destinationAbsent=not output.exists(),logSha256=sha(case/'result.log')))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(root/'report.json',dict(passed=True,inputs=inputs,cases=rows,thirdPartyFixturesUsed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,controls=len(rows))))


if __name__=='__main__':main()
