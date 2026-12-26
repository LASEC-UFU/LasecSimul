"""Closed single-capture delta over the accepted public checkpoint recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import shutil
from native_packet_sdk import child,packet,sha,save
from native_checkpoint_update import apply,load as parent_load,PROFILE_SHA256 as BASE_UPDATE

KIND='arm-public-checkpoint-single-capture-v5'
PROFILE_SHA256='c68c003a3a2169f18c2cc5c9f1ecda709c5376535cddebaa0c889567bdde66c1'
REFERENCE_PROVIDER='8e80568a2f1cddec59c0df009f00a55906dee5b115f252122fd0f4681ebe6524'
NAMES=tuple('fs/project/engine/cpu/tcg/'+name for name in ('arm_snapshot.c','arm_snapshot_internal.h','arm_checkpoint.inc'))


def load(root,recipe,manifest):
    assert sha(manifest)==PROFILE_SHA256,'unreviewed single-capture profile'
    data=json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data)=={'version','kind','baseRecipeSha256','baseUpdate','baseUpdateSha256','referenceProviderSha256',
        'referenceBuildSha256','referenceFunctionalSha256','referencePerformanceSha256','updates'}
    assert data['version']==5 and data['kind']==KIND and recipe['version']==8
    assert sha(root/'recipe.json')==data['baseRecipeSha256'] and data['referenceProviderSha256']==REFERENCE_PROVIDER
    base=child(manifest.parent,data['baseUpdate']);assert sha(base)==data['baseUpdateSha256']==BASE_UPDATE
    inherited=parent_load(root,recipe,base);assert inherited['data']['version']==4
    result=dict(inherited['payloads']);inputs=dict(inherited['inputs'])
    inputs[str(manifest)]=sha(manifest);inputs[str(Path(__file__).resolve())]=sha(__file__)
    assert set(data['updates'])==set(NAMES)
    for name,row in data['updates'].items():
        assert set(row)=={'beforeSha256','afterSha256','payload','payloadSha256'}
        child(root,name);original=result.get(name)
        if original is None:original=child(root,name).read_bytes()
        assert hashlib.sha256(original).hexdigest()==row['beforeSha256'],name
        payload=child(manifest.parent,row['payload']);assert sha(payload)==row['payloadSha256']
        updated=apply(original,json.loads(payload.read_text(encoding='utf-8')))
        assert hashlib.sha256(updated).hexdigest()==row['afterSha256'],name
        result[name]=updated;inputs[str(payload)]=sha(payload)
    return dict(data=data,payloads=result,inputs=inputs,identity=dict(kind=KIND,baseRecipeSha256=data['baseRecipeSha256'],ownedUpdateSha256=sha(manifest)))


def prepare(a):
    root=a.packet.resolve();recipe=packet(root);base=a.base_update.resolve();assert sha(base)==BASE_UPDATE
    inherited=parent_load(root,recipe,base)
    reports={name:json.loads(getattr(a,name).read_text(encoding='utf-8')) for name in ('build','functional','performance')}
    assert all(report['passed'] for report in reports.values())
    assert reports['functional']['functionalProcesses']==470 and reports['functional']['negativeControls']==2
    assert reports['performance']['measuredWindows']==420 and reports['performance']['profileProcesses']==24
    assert reports['build']['metadata']['fast']==reports['build']['metadata']['reference']
    assert reports['build']['fastHasNoDiagnosticCheck'] and reports['build']['diagnosticByteComparison']
    for report in reports.values():
        for group in ('inputs','generated','artifacts','closures'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    destination=out/'base';destination.mkdir();shutil.copy2(base,destination/'owned-update.json')
    for file in inherited['inputs']:
        file=Path(file)
        if file==base or not file.is_relative_to(base.parent):continue
        target=child(destination,file.relative_to(base.parent));target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(file,target)
    updates={};project=Path(__file__).resolve().parents[3]
    for index,name in enumerate(sorted(NAMES)):
        original=inherited['payloads'].get(name)
        if original is None:original=child(root,name).read_bytes()
        source=project/Path(name).relative_to('fs/project');assert sha(source)==reports['build']['inputs'][str(source)]
        after=source.read_bytes();first=original.decode('utf-8');second=after.decode('utf-8')
        normalize='\r\n' in first and '\r\n' not in second
        if normalize:first=first.replace('\r\n','\n')
        edits=[[i,j,second[k:l]] for tag,i,j,k,l in difflib.SequenceMatcher(None,first,second,autojunk=False).get_opcodes() if tag!='equal']
        delta=dict(normalizeNewlines=normalize,edits=edits);assert apply(original,delta)==after
        payload=out/('delta-'+str(index)+'.json');save(payload,delta)
        updates[name]=dict(beforeSha256=hashlib.sha256(original).hexdigest(),afterSha256=sha(source),payload=payload.name,payloadSha256=sha(payload))
    profile=out/'owned-update.json'
    save(profile,dict(version=5,kind=KIND,baseRecipeSha256=sha(root/'recipe.json'),baseUpdate='base/owned-update.json',baseUpdateSha256=BASE_UPDATE,
        referenceProviderSha256=REFERENCE_PROVIDER,referenceBuildSha256=sha(a.build),referenceFunctionalSha256=sha(a.functional),
        referencePerformanceSha256=sha(a.performance),updates=updates))
    print(json.dumps(dict(passed=True,profile=str(profile),sha256=sha(profile),updates=3,totalPayloads=len(set(inherited['payloads'])|set(updates)))))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','base-update','build','functional','performance','output'):p.add_argument('--'+name,type=Path,required=True)
    prepare(p.parse_args())

if __name__=='__main__':main()
