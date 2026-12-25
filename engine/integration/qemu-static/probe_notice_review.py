"""Check that notice choices stay bound to exact files and explicit alternatives.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
from native_packet_sdk import sha,save
from review_artifact_notices import choose_bsd


def main():
    assert __debug__
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    policy=dict(choice='BSD-2-Clause',requiredExpression='(GPL-2.0-or-later OR BSD-2-Clause)',files={'owned/fdt.c':'a'*64})
    row=dict(path='owned/fdt.c',sha256='a'*64)
    classification=dict(license=policy['requiredExpression'],attention='review-expression')
    assert choose_bsd(row,classification,policy)['selectedLicense']=='BSD-2-Clause'
    rows=[dict(case='exact-allowed-choice',passed=True)]
    for label in ('changed-file','changed-expression','changed-choice','missing-expression-review'):
        r,c,p=copy.deepcopy(row),copy.deepcopy(classification),copy.deepcopy(policy)
        if label=='changed-file':r['sha256']='b'*64
        elif label=='changed-expression':c['license']='GPL-2.0-only AND BSD-2-Clause'
        elif label=='changed-choice':p['choice']='GPL-2.0-only'
        else:c['attention']='none'
        try:choose_bsd(r,c,p)
        except AssertionError:pass
        else:raise AssertionError(label+' accepted')
        rows.append(dict(case=label,passed=True))
    assert choose_bsd(dict(path='owned/dtc.c',sha256='a'*64),classification,policy) is None
    rows.append(dict(case='outside-allowlist-unchanged',passed=True))
    classifier=Path(__file__).resolve().parents[1]/'inproc/license_notices.py'
    spec=importlib.util.spec_from_file_location('tested_notice_classifier',classifier)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    pd='''/**
 * This file has no copyright assigned and is placed in the Public Domain.
 * This file is part of the mingw-w64 runtime package.
 * No warranty is given; refer to the file DISCLAIMER.PD within this package.
 */'''
    text=pd+'\n'+(' ' * 13000)+'\n/* Copyright Another author */'
    assert module.classify(text[:12000])['attention']=='none'
    assert module.referenced_leading_notice(text,[])['attention']=='review'
    rows.append(dict(case='late-extra-notice-not-cleared',passed=True))
    tool=Path(__file__).with_name('review_artifact_notices.py')
    save(output/'report.json',dict(passed=True,cases=rows,inputs={str(path):sha(path) for path in (Path(__file__).resolve(),tool,classifier)},
        thirdPartyFixturesUsed=False,licenseApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,controls=len(rows))))


if __name__=='__main__':main()
