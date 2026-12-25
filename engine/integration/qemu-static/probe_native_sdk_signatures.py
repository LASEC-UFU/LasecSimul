"""Test fail-closed SDK signature verification and status interpretation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
import subprocess
import sys
from native_packet_sdk import sha,save
from native_sdk_signatures import valid_status


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('package','gpg','gpgv','keyring','python','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('provision_signed_native_sdk.py')
    verifier=tool.with_name('native_sdk_signatures.py')
    descriptor=args.package/'sdk-packages.json'
    model=json.loads(descriptor.read_text())
    smallest=min(model['packages'],key=lambda row:row['bytes'])
    another=next(row for row in model['packages'] if row['name']!=smallest['name'])
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),tool,verifier,descriptor,args.keyring,args.gpg,args.gpgv)}
    rows=[]
    for label in ('descriptor','payload-hash','bad-signature','missing-key','swapped-signature','optimized-python'):
        root=output/label
        package=root/'package'
        (package/'payload').mkdir(parents=True)
        fixture=copy.deepcopy(model)
        fixture['packages']=[copy.deepcopy(smallest)]
        fixture['sdkFiles']=dict(smallest['selectedFiles'])
        row=fixture['packages'][0]
        archive=package/row['archive']
        signature=archive.with_name(archive.name+'.sig')
        shutil.copy2(args.package/row['archive'],archive)
        shutil.copy2((args.package/row['archive']).with_name(archive.name+'.sig'),signature)
        if label in ('payload-hash','bad-signature'):
            with archive.open('r+b') as stream:
                stream.seek(20);byte=stream.read(1);stream.seek(20);stream.write(bytes([byte[0]^1]))
            if label=='bad-signature':row['archiveSha256']=sha(archive)
        elif label=='swapped-signature':
            source=args.package/another['archive']
            shutil.copy2(source.with_name(source.name+'.sig'),signature)
            row['signatureSha256']=sha(signature)
        save(package/'sdk-packages.json',fixture)
        (package/'sdk-packages.sha256').write_text(sha(package/'sdk-packages.json')+'\n')
        if label=='descriptor':
            with (package/'sdk-packages.json').open('ab') as stream:stream.write(b' ')
        keyring=args.keyring.resolve()
        if label=='missing-key':
            keyring=root/'empty-keyring.gpg';keyring.write_bytes(b'')
        destination=root/'provision'
        command=[str(args.python.resolve()),'-B']+(['-O'] if label=='optimized-python' else [])
        command += [str(tool),'--package',str(package),'--gpg',str(args.gpg.resolve()),'--gpgv',str(args.gpgv.resolve()),
            '--keyring',str(keyring),'--output',str(destination)]
        done=subprocess.run(command,capture_output=True)
        (root/'result.log').write_bytes(done.stdout+done.stderr)
        assert done.returncode!=0 and not (destination/'restored sdk with spaces').exists(),label
        if label in ('bad-signature','swapped-signature','missing-key'):
            status=(destination/'signatures/verify-00.stdout').read_bytes()
            assert (b'[GNUPG:] BADSIG ' in status) if label!='missing-key' else (b'[GNUPG:] NO_PUBKEY ' in status),label
        if label=='optimized-python':assert not destination.exists()
        rows.append(dict(case=label,passed=True,sdkCreated=False,returncode=done.returncode,
            logSha256=sha(root/'result.log')))
    fingerprint='1'*40
    good=('[GNUPG:] GOODSIG '+fingerprint[-16:]+' owned fixture\n[GNUPG:] VALIDSIG '+fingerprint+
        ' 2026-12-25 1798156800 0 4 0 1 10 00 '+fingerprint+'\n').encode()
    assert valid_status(0,good)['primaryFingerprint']==fingerprint
    rows.append(dict(case='valid-status-shape',passed=True))
    for label,rc,body in (
        ('expired-status',0,good+b'[GNUPG:] EXPKEYSIG owned\n'),
        ('revoked-status',0,good+b'[GNUPG:] REVKEYSIG owned\n'),
        ('failure-status',0,good+b'[GNUPG:] FAILURE verify 1\n'),
        ('nonzero-exit',1,good),
        ('duplicate-status',0,good+good),
        ('missing-good-status',0,good.split(b'\n',1)[1])):
        try:valid_status(rc,body)
        except AssertionError:pass
        else:raise AssertionError(label+' accepted')
        rows.append(dict(case=label,passed=True))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(output/'report.json',dict(passed=True,inputs=inputs,cases=rows,
        realPackageVerificationNegativeCases=6,syntheticStatusCases=7,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,controls=len(rows))))


if __name__=='__main__':main()
