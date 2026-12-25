"""Publish reproducible notice-review metadata while keeping previews private.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile
from native_packet_sdk import sha,save


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('campaign','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    root=args.campaign.resolve();output=args.output.resolve()
    review=root/'review-spdx-whitespace'
    report=json.loads((review/'report.json').read_text())
    controls=json.loads((root/'controls/report.json').read_text())
    tests=json.loads((root/'classifier-tests/report.json').read_text())
    assert report['passed'] and controls['passed'] and tests['passed']
    assert report['measuredInputs']==2161 and report['sourceBytesUnchanged'] and report['libfdtChoices']==10
    assert len(controls['cases'])==7 and tests['testCases']==17
    assert sum(v for k,v in report['baselineAttention'].items() if k!='none')==641
    assert sum(v for k,v in report['reviewedAttention'].items() if k!='none')==531
    for data in (report,controls):
        for name,digest in data['inputs'].items():assert sha(name)==digest,name
    for name,digest in report['outputs'].items():assert sha(review/name)==digest,name
    for name,digest in report['privateNoticeFiles'].items():assert sha(review/'private-notice-preview'/name)==digest,name
    assert sha(root/'classifier-tests/tests.log')==tests['logSha256']
    paths={}
    for name in ('report.json','notice-inputs.json','changes.json','elections.json'):
        paths['review/'+name]=review/name
    paths.update({
        'controls/report.json':root/'controls/report.json',
        'tests/report.json':root/'classifier-tests/report.json',
        'tests/tests.log':root/'classifier-tests/tests.log',
        'baseline/previous_classifier.py':root/'previous_classifier.py',
        'baseline/certificate.json':root/'baseline-certificate.json',
        'attempt/failure.json':root/'review/failure.json',
        'attempt/before-spdx-whitespace-fix.py':root/'review/owned-tool-before-spdx-whitespace-fix.py'})
    for name in ('review_artifact_notices.py','probe_notice_review.py','collect_notice_review.py','arm-v8-notice-policy.json'):
        paths['owned-tools/'+name]=Path(__file__).with_name(name)
    base=Path(__file__).resolve().parents[3]
    paths['owned-tools/license_notices.py']=base/'engine/integration/inproc/license_notices.py'
    paths['owned-tools/license_notices_test.py']=base/'engine/tests/license_notices_test.py'
    assert sha(paths['owned-tools/license_notices.py'])==tests['classifierSha256']
    assert sha(paths['owned-tools/license_notices_test.py'])==tests['sourceSha256']
    output.mkdir(parents=True,exist_ok=False)
    archive=output/'evidencia-texto.zip';table=[]
    with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_DEFLATED) as z:
        for name,path in sorted(paths.items()):
            raw=path.read_bytes();raw.decode('utf-8')
            assert b'\0' not in raw
            z.writestr(name,raw)
            table.append(dict(path=name,sha256=sha(path),bytes=len(raw)))
    with zipfile.ZipFile(archive) as z:
        assert set(z.namelist())==set(paths)
        for row in table:assert hashlib.sha256(z.read(row['path'])).hexdigest()==row['sha256']
    save(output/'manifesto.json',dict(passed=True,archiveSha256=sha(archive),entries=table,
        vendorBodiesPublished=False,privateNoticePreviewsPublished=False,binariesPublished=False,pcTelemetryPublished=False,
        licenseApproval=False,distributionApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(table),archiveSha256=sha(archive))))


if __name__=='__main__':main()
