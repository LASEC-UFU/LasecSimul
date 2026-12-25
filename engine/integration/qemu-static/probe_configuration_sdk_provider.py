"""Check configuration SDK preflight refusal before extraction or GPG launch.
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
from native_packet_sdk import sha,save


def main():
    assert __debug__ and sys.version_info>=(3,14)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    root=args.output.resolve()
    root.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('configuration_sdk_provider.py')
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),tool)}
    rows=[]
    for label in ('descriptor','local-archive','cached-archive','signature','escape','coverage','existing-output','optimized-python'):
        case=root/label
        package=case/'package'
        package.mkdir(parents=True)
        body=b'owned fixture\n'
        files={'usr/bin/owned.exe':hashlib.sha256(body).hexdigest()}
        with tarfile.open(package/'local.tar','w') as stream:
            entry=tarfile.TarInfo('usr/bin/owned.exe');entry.size=len(body)
            stream.addfile(entry,io.BytesIO(body))
        (package/'cached.zst').write_bytes(b'owned cached placeholder')
        (package/'cached.zst.sig').write_bytes(b'owned signature placeholder')
        row=dict(name='owned',version='1',source='installed-files-no-cached-archive',selectedFiles=dict(files))
        model=dict(schema=1,files=dict(files),localFiles=dict(files),packages=[row],
            localArchive='local.tar',localArchiveSha256=sha(package/'local.tar'))
        if label in ('cached-archive','signature'):
            row.update(source='cached-package',archive='cached.zst',archiveSha256=sha(package/'cached.zst'),
                signatureSha256=sha(package/'cached.zst.sig'))
            row['archiveSha256' if label=='cached-archive' else 'signatureSha256']='0'*64
        elif label=='local-archive':model['localArchiveSha256']='0'*64
        elif label=='escape':model['files']['../escape']='0'*64
        elif label=='coverage':model['files']['usr/bin/missing.exe']='0'*64
        save(package/'configuration-sdk.json',model)
        (package/'configuration-sdk.sha256').write_text(sha(package/'configuration-sdk.json')+'\n')
        if label=='descriptor':
            with (package/'configuration-sdk.json').open('ab') as stream:stream.write(b' ')
        destination=case/'sdk'
        if label=='existing-output':
            destination.mkdir();(destination/'sentinel').write_bytes(b'keep')
        command=[sys.executable,'-B']+(['-O'] if label=='optimized-python' else [])
        command += [str(tool),'restore','--package',str(package),'--output',str(destination),
            '--gpg',str(case/'never-run-gpg'),'--gpgv',str(case/'never-run-gpgv'),'--keyring',str(case/'never-read-keyring')]
        done=subprocess.run(command,capture_output=True)
        (case/'result.log').write_bytes(done.stdout+done.stderr)
        assert done.returncode!=0,label
        expected={'descriptor':'configuration SDK descriptor changed','local-archive':'local runtime archive changed',
            'cached-archive':'configuration package archive changed','signature':'configuration signature changed',
            'escape':'path escapes root','coverage':'assert declared==model',
            'existing-output':'configuration SDK destination exists','optimized-python':'verification requires Python without -O'}[label]
        assert expected.encode() in done.stderr,label
        assert not destination.with_name(destination.name+'-signatures').exists(),label
        if label=='existing-output':assert (destination/'sentinel').read_bytes()==b'keep'
        else:assert not destination.exists(),label
        rows.append(dict(case=label,passed=True,gpgInvoked=False,sdkExtracted=False,returncode=done.returncode,
            logSha256=sha(case/'result.log')))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(root/'report.json',dict(passed=True,inputs=inputs,cases=rows,thirdPartyFixturesUsed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=len(rows))))


if __name__=='__main__':main()
