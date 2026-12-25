"""Verify all pinned package signatures before restoring the compiler SDK.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from native_packet_sdk import sha,save
from native_sdk_packages import restore


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    if sys.version_info<(3,14):raise SystemExit('Python 3.14+ with stdlib zstd is required')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('package','gpg','gpgv','keyring','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    directory=Path(__file__).resolve().parent
    inputs={str(path):sha(path) for path in (Path(__file__).resolve(),directory/'native_sdk_packages.py',directory/'native_sdk_signatures.py')}
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    command=[sys.executable,'-B',str(directory/'native_sdk_signatures.py'),
        '--package',str(args.package.resolve()),'--gpg',str(args.gpg.resolve()),'--gpgv',str(args.gpgv.resolve()),
        '--keyring',str(args.keyring.resolve()),'--output',str(output/'signatures')]
    with (output/'verification.log').open('wb') as stream:
        done=subprocess.run(command,stdout=stream,stderr=subprocess.STDOUT)
    save(output/'command.json',dict(command=command,returncode=done.returncode,logSha256=sha(output/'verification.log')))
    assert done.returncode==0,'signature validation failed; SDK not restored'
    report=output/'signatures/report.json'
    signature=json.loads(report.read_text())
    assert signature['passed'] and signature['signatureValidationPerformed']
    assert not signature['externalTrustAnchorEstablished']
    assert signature['sdkPackageRecipeSha256']==sha(args.package/'sdk-packages.json')
    sdk=output/'restored sdk with spaces'
    restore(argparse.Namespace(package=args.package,output=sdk))
    sdk_report=sdk.with_name(sdk.name+'-restoration.json')
    restored=json.loads(sdk_report.read_text())
    assert restored['passed'] and restored['sdkPackageRecipeSha256']==signature['sdkPackageRecipeSha256']
    assert restored['packages']==signature['verifiedPackages']
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(output/'report.json',dict(passed=True,inputs=inputs,sdkPackageRecipeSha256=signature['sdkPackageRecipeSha256'],
        signatureReport=str(report),signatureReportSha256=sha(report),sdkRestoreReport=str(sdk_report),
        sdkRestoreReportSha256=sha(sdk_report),sdk=str(sdk),files=restored['files'],
        signaturesVerifiedBeforeSdkCreation=True,verifiedPackages=signature['verifiedPackages'],
        verificationAgainstSuppliedKeyring=True,externalTrustAnchorEstablished=False,
        installedSdkRead=False,networkUsed=False,sourceCorrespondenceComplete=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,verifiedPackages=signature['verifiedPackages'],restoredSdkFiles=restored['files'])))


if __name__=='__main__':main()
