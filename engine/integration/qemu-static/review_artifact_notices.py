"""Replay a frozen notice audit, recognize referenced grants and record BSD choice.
Notice materials are private previews; distribution approval remains open.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import importlib.util
import json
from pathlib import Path,PurePosixPath
import re
import sys
import tarfile
import types
import urllib.parse
from native_packet_sdk import sha,save
from test_context_retirement import verify
from reobtain_sdk_sources import tar_mode


def choose_bsd(row,classification,policy):
    expected=policy['files'].get(row['path'])
    if expected is None:return None
    assert policy['choice']=='BSD-2-Clause'
    assert policy['requiredExpression']=='(GPL-2.0-or-later OR BSD-2-Clause)'
    assert row['sha256']==expected,'elected source changed'
    assert classification['license']==policy['requiredExpression'],'elected expression changed'
    assert classification['attention']=='review-expression'
    return dict(type='recorded-license-choice',selectedLicense='BSD-2-Clause',
        upstreamExpression=classification['license'],sourceSha256=expected)


def public_classification(module,raw,generated):
    result={key:value for key,value in module.classify(raw[:12000].decode('utf-8',errors='replace')).items()
        if key not in ('notices','permissiveNotices')}
    if generated and result['attention']=='inheritance-review':
        result=dict(license='generated-no-explicit-notice',attention='generated-review')
    return result


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    if sys.version_info<(3,14):raise SystemExit('Python 3.14+ with stdlib zstd is required')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('audit','native','previous-classifier','policy','dtc-source','sdk-sources','sdk-verification','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    before=json.loads((args.audit/'report.json').read_text())
    assert before['passed'] and before['measuredDependencyFiles']==2161
    old_raw=args.previous_classifier.read_bytes()
    code_path=Path(__file__).resolve().parents[1]/'inproc/license_notices.py'
    assert before['inputs'][str(code_path)]==sha(args.previous_classifier),'previous classifier identity differs'
    previous=types.ModuleType('previous_classifier');exec(compile(old_raw,str(args.previous_classifier),'exec'),previous.__dict__)
    spec=importlib.util.spec_from_file_location('reviewed_classifier',code_path)
    current=importlib.util.module_from_spec(spec);spec.loader.exec_module(current)
    for name,digest in before['inputs'].items():
        if Path(name).resolve()!=code_path:assert sha(name)==digest,name
    records=json.loads((args.audit/'notice-inputs.json').read_text())
    assert sha(args.audit/'notice-inputs.json')==before['artifacts']['notice-inputs.json']
    policy=json.loads(args.policy.read_text())
    assert policy['schema']==1 and policy['profile']=='frozen-arm-v8'
    assert policy['baselineAuditSha256']==sha(args.audit/'report.json')
    assert len(policy['libfdt']['files'])==10
    native=json.loads(args.native.read_text());verify(native)
    assert native['providerSha256']==before['referenceProviderSha256']
    source=Path(native['provider']).parent/'source';sdk=Path(native['sdkRoot'])
    checked=json.loads(args.sdk_verification.read_text())
    retrieval=json.loads((args.sdk_sources/'report.json').read_text())
    assert checked['passed'] and checked['unresolved']==[] and retrieval['passed']
    assert checked['inputs'][str((args.sdk_sources/'report.json').resolve())]==sha(args.sdk_sources/'report.json')
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    preview=output/'private-notice-preview';preview.mkdir()
    inputs={str(path.resolve()):sha(path) for path in (Path(__file__),code_path,args.audit/'report.json',args.audit/'notice-inputs.json',
        args.native,args.previous_classifier,args.policy,args.sdk_verification,args.sdk_sources/'report.json')}
    references={}
    headers=next(row for row in checked['packages'] if row['base']=='mingw-w64-headers')
    export=headers['vcsExports'][0]
    git_dir=next(value.split('=',1)[1] for value in export['commands'][0]['command'] if value.startswith('--git-dir='))
    tree=Path(git_dir).parent/'source-export.tar';assert sha(tree)==export['exportSha256']
    with tarfile.open(tree) as stream:
        member=stream.getmember('DISCLAIMER.PD');raw=stream.extractfile(member).read()
    assert b'no copyright assigned' in raw and b'WITHOUT ANY WARRANTY' in raw
    (preview/'MINGW-DISCLAIMER.PD').write_bytes(raw)
    references['DISCLAIMER.PD']=dict(sha256=sha(preview/'MINGW-DISCLAIMER.PD'),sourceExportSha256=sha(tree),commit=export['commit'])
    gcc=next(row for row in retrieval['sourcePackages'] if row['base']=='mingw-w64-gcc')
    archive=args.sdk_sources/'payload'/Path(urllib.parse.urlsplit(gcc['archive']['url']).path).name
    assert sha(archive)==gcc['archive']['sha256']
    with tarfile.open(archive,tar_mode(archive)) as outer:
        for member in outer:
            name=PurePosixPath(member.name).name
            if not (member.isfile() and name.startswith('gcc-') and name.endswith(('.tar.xz','.tar.gz','.tar.zst','.tar.bz2'))):continue
            with outer.extractfile(member) as inner_file,tarfile.open(fileobj=inner_file,mode=tar_mode(Path(name))) as inner:
                for nested in inner:
                    basename=PurePosixPath(nested.name).name
                    if basename not in ('COPYING3','COPYING.RUNTIME') or not nested.isfile():continue
                    (preview/('GCC-'+basename)).write_bytes(inner.extractfile(nested).read())
                    references[basename]=dict(sha256=sha(preview/('GCC-'+basename)),sourceArchiveSha256=sha(archive),member=nested.name)
                    if all(key in references for key in ('COPYING3','COPYING.RUNTIME')):break
            break
    assert all(key in references for key in ('COPYING3','COPYING.RUNTIME')),'GCC referenced notices absent'
    for name,expected in (('BSD-2-Clause',policy['libfdt']['licenseFileSha256']),('README.license',policy['libfdt']['policyFileSha256'])):
        path=args.dtc_source/name;assert sha(path)==expected
        inputs[str(path.resolve())]=expected
        (preview/('LIBFDT-'+name)).write_bytes(path.read_bytes())
    context={'path','origin','package','sha256','generatedByBoundRecipe','scannedPrefixBytes'}
    after=[];changes=[];elections=[];copyrights=[]
    for row in records:
        path=sdk/row['path'].removeprefix('ucrt64/') if row['origin']=='sdk' else source/row['path']
        raw=path.read_bytes();assert hashlib.sha256(raw).hexdigest()==row['sha256'],row['path']
        old=public_classification(previous,raw,row['generatedByBoundRecipe'])
        assert old=={key:value for key,value in row.items() if key not in context},('baseline cannot be replayed',row['path'])
        classification=public_classification(current,raw,row['generatedByBoundRecipe'])
        resolution=None
        if classification['license']=='public-domain-declaration' and classification['attention']=='none':
            full=current.referenced_leading_notice(raw.decode('utf-8',errors='replace'),[])
            if full['attention']!='none':
                classification=full
            else:
                assert row['origin']=='sdk' and row['package']=='mingw-w64-ucrt-x86_64-headers','public-domain reference owner not verified'
                resolution=dict(type='explicit-declaration-reference-bound',referenceSha256=references['DISCLAIMER.PD']['sha256'])
        election=choose_bsd(row,classification,policy['libfdt'])
        if election:
            relative=row['path'].split('native/src-module/subprojects/dtc/',1)[1]
            upstream=args.dtc_source/relative;assert sha(upstream)==row['sha256']
            ids={value.strip() for value in re.findall(r'SPDX-License-Identifier:\s*([^\r\n*]+)',raw.decode('utf-8'))}
            assert ids=={policy['libfdt']['requiredExpression']},'additional SPDX expression present in elected file'
            notices=[match[0] for match in re.finditer(r'/\*.*?\*/|//[^\n]*',raw.decode('utf-8'),re.S)
                if re.search(r'copyright|SPDX-License-Identifier',match[0],re.I)]
            assert notices
            copyrights.append('File: '+relative+'\n'+'\n'.join(notices)+'\n')
            elections.append(dict(path=row['path'],**election));resolution=election
            classification=dict(classification,attention='none',selectedLicense='BSD-2-Clause')
        new={**{key:row[key] for key in context},**classification}
        if resolution:new['noticeResolution']=resolution
        after.append(new)
        if new!=row:changes.append(dict(path=row['path'],sha256=row['sha256'],before={key:value for key,value in row.items() if key not in context},
            after={key:value for key,value in new.items() if key not in context}))
    assert len(elections)==10
    (preview/'LIBFDT-copyright-notices.txt').write_text('\n'.join(copyrights),encoding='utf-8',newline='\n')
    for row in records:
        path=sdk/row['path'].removeprefix('ucrt64/') if row['origin']=='sdk' else source/row['path']
        assert sha(path)==row['sha256']
    verify(native)
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(output/'notice-inputs.json',after);save(output/'changes.json',changes);save(output/'elections.json',elections)
    save(output/'report.json',dict(passed=True,inputs=inputs,baselineAuditSha256=sha(args.audit/'report.json'),
        referenceProviderSha256=native['providerSha256'],measuredInputs=len(records),sourceBytesUnchanged=True,
        baselineAttention=before['noticeAttention'],reviewedAttention=dict(sorted(Counter(row['attention'] for row in after).items())),
        changedRecords=len(changes),libfdtChoices=len(elections),references=references,
        privateNoticeFiles={path.name:sha(path) for path in preview.iterdir()},
        outputs={name:sha(output/name) for name in ('notice-inputs.json','changes.json','elections.json')},
        compiledCodeChanged=False,providerPromoted=False,allRequiredNoticesDelivered=False,
        licenseApproval=False,distributionApproval=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,inputs=len(records),changedRecords=len(changes),libfdtChoices=len(elections))))


if __name__=='__main__':main()
