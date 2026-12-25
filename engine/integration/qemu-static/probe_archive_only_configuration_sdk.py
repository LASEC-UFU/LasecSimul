"""Ensure archive-only SDK descriptors cannot reintroduce local fallback.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import subprocess
import sys
from native_packet_sdk import sha,save


def main():
    assert __debug__ and sys.version_info>=(3,14)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    root=args.output.resolve()
    root.mkdir(parents=True,exist_ok=False)
    provider=Path(__file__).with_name('configuration_sdk_provider.py')
    builder=provider.with_name('archive_only_configuration_sdk.py')
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),provider,builder)}
    rows=[]
    for label in ('local-files','local-tar','installed-source','selection-mismatch'):
        case=root/label
        package=case/'package';package.mkdir(parents=True)
        row=dict(source='cached-package',selectedFiles={},archivedFiles={})
        model=dict(schema=2,localFiles={},files={},packages=[row])
        if label=='local-files':model['localFiles']['usr/bin/owned.exe']='0'*64
        elif label=='local-tar':model['localArchive']='forbidden.tar'
        elif label=='installed-source':row['source']='installed-files-no-cached-archive'
        else:row['selectedFiles']['usr/bin/owned.exe']='0'*64
        save(package/'configuration-sdk.json',model)
        (package/'configuration-sdk.sha256').write_text(sha(package/'configuration-sdk.json')+'\n')
        destination=case/'sdk'
        done=subprocess.run([sys.executable,'-B',str(provider),'restore','--package',str(package),
            '--output',str(destination),'--gpg','never-run','--gpgv','never-run','--keyring','never-read'],capture_output=True)
        (case/'result.log').write_bytes(done.stdout+done.stderr)
        assert done.returncode!=0 and b'AssertionError' in done.stderr,label
        assert not destination.exists() and not destination.with_name('sdk-signatures').exists(),label
        rows.append(dict(case=label,passed=True,gpgInvoked=False,sdkCreated=False,logSha256=sha(case/'result.log')))
    case=root/'incomplete-retrieval';case.mkdir()
    parent=case/'parent';parent.mkdir()
    save(parent/'configuration-sdk.json',dict(schema=1,packages=[]))
    (parent/'configuration-sdk.sha256').write_text(sha(parent/'configuration-sdk.json')+'\n')
    downloads=case/'downloads';downloads.mkdir()
    save(downloads/'report.json',dict(passed=True,configurationSdkSha256=sha(parent/'configuration-sdk.json'),
        retrievedPackages=60,requestedPackages=61))
    output=case/'package'
    done=subprocess.run([sys.executable,'-B',str(builder),'--package',str(parent),
        '--downloads',str(downloads),'--output',str(output)],capture_output=True)
    (case/'result.log').write_bytes(done.stdout+done.stderr)
    assert done.returncode!=0 and b'AssertionError' in done.stderr and not output.exists()
    rows.append(dict(case='incomplete-retrieval',passed=True,packageCreated=False,logSha256=sha(case/'result.log')))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(root/'report.json',dict(passed=True,inputs=inputs,cases=rows,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=len(rows))))


if __name__=='__main__':main()
