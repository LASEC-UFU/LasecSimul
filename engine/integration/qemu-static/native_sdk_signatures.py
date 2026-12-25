"""Validate pinned SDK package signatures with established GnuPG tools.
Verification is against the supplied local keyring, not a new trust anchor.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
from native_packet_sdk import sha,save,child

REJECTED={'BADSIG','ERRSIG','EXPSIG','EXPKEYSIG','REVKEYSIG','KEYEXPIRED',
    'SIGEXPIRED','NO_PUBKEY','ERROR','FAILURE','NODATA'}


def valid_status(returncode,body):
    records=[]
    for line in body.decode('utf-8',errors='strict').splitlines():
        assert line.startswith('[GNUPG:] '),'unexpected GnuPG status output'
        records.append(line.removeprefix('[GNUPG:] ').split())
    assert returncode==0,'GnuPG signature verification failed'
    assert not any(row and row[0] in REJECTED for row in records),'GnuPG reported invalid/expired/revoked data'
    goods=[row for row in records if row and row[0]=='GOODSIG']
    valid=[row for row in records if row and row[0]=='VALIDSIG']
    assert len(goods)==len(valid)==1,'expected exactly one valid package signature'
    row=valid[0]
    assert len(row)==11 and len(row[1])==len(row[10])==40,'unexpected signing fingerprint format'
    assert all(c in '0123456789ABCDEF' for value in (row[1],row[10]) for c in value)
    return dict(signingFingerprint=row[1],primaryFingerprint=row[10],signatureDate=row[2],
        signatureTimestamp=row[3],publicKeyAlgorithm=row[7],digestAlgorithm=row[8])


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('package','gpg','gpgv','keyring','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    package=args.package.resolve()
    descriptor=package/'sdk-packages.json'
    assert sha(descriptor)==(package/'sdk-packages.sha256').read_text().strip(),'SDK package descriptor changed'
    model=json.loads(descriptor.read_text())
    assert model['schema']==1 and model['packages']
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),args.gpg,args.gpgv,args.keyring,descriptor)}
    pairs=[]
    for row in model['packages']:
        archive=child(package,row['archive'])
        signature=archive.with_name(archive.name+'.sig')
        assert sha(archive)==row['archiveSha256'],'SDK package archive changed'
        assert row['signatureSha256'] and sha(signature)==row['signatureSha256'],'SDK package signature changed'
        pairs.append((row,archive,signature))
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    home=output/'gpg-home'
    home.mkdir()
    # Relative keyring paths avoid MSYS GnuPG interpreting a drive letter as a URL.
    shutil.copy2(args.keyring,home/'source-keyring.gpg')
    commands=[]
    def run(label,command):
        done=subprocess.run(list(map(str,command)),cwd=home,capture_output=True)
        (output/(label+'.stdout')).write_bytes(done.stdout)
        (output/(label+'.stderr')).write_bytes(done.stderr)
        commands.append(dict(name=label,command=list(map(str,command)),returncode=done.returncode,
            stdoutSha256=sha(output/(label+'.stdout')),stderrSha256=sha(output/(label+'.stderr'))))
        save(output/'commands.json',commands)
        return done
    if (home/'source-keyring.gpg').read_bytes().lstrip().startswith(b'-----BEGIN PGP PUBLIC KEY BLOCK-----'):
        done=run('dearmor',[args.gpg.resolve(),'--no-options','--batch','--homedir','.',
            '--dearmor','--output','binary-keyring.gpg','source-keyring.gpg'])
        assert done.returncode==0,'keyring conversion failed'
    else:shutil.copy2(home/'source-keyring.gpg',home/'binary-keyring.gpg')
    keyring_sha=sha(home/'binary-keyring.gpg')
    results=[]
    for index,(row,archive,signature) in enumerate(pairs):
        done=run('verify-%02d'%index,[args.gpgv.resolve(),'--homedir','.',
            '--keyring','./binary-keyring.gpg','--status-fd','1',signature,archive])
        status=valid_status(done.returncode,done.stdout)
        results.append(dict(name=row['name'],version=row['version'],archiveSha256=sha(archive),
            signatureSha256=sha(signature),passed=True,**status))
        print('verified package:',row['name'],flush=True)
    for name,digest in inputs.items():assert sha(name)==digest,name
    for row,archive,signature in pairs:
        assert sha(archive)==row['archiveSha256'] and sha(signature)==row['signatureSha256']
    assert sha(home/'binary-keyring.gpg')==keyring_sha
    save(output/'report.json',dict(passed=True,inputs=inputs,sdkPackageRecipeSha256=sha(descriptor),
        packages=results,verifiedPackages=len(results),binaryKeyringSha256=keyring_sha,
        signatureValidationPerformed=True,verificationAgainstSuppliedKeyring=True,
        externalTrustAnchorEstablished=False,trustAndRevocationPolicyFullyAudited=False,
        automaticKeyRetrieval=False,networkUsed=False,installedKeyringModified=False,
        sourceCorrespondenceComplete=False,licenseApproval=False,fullAuditComplete=False))


if __name__=='__main__':main()
