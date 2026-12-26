"""Closed CPU/common/DWT numeric producer update over the NVIC recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import shutil
from native_packet_sdk import child,packet,sha,save
from native_checkpoint_update import apply
from native_nvic_snapshot_update import load as parent_load,PROFILE_SHA256 as BASE_UPDATE

KIND='arm-public-checkpoint-cpu-numeric-v7'
PROFILE_SHA256='d186668877b7fa00d27da6570514760e40be2c8fe41d89dc1be0f5ca22f253d1'
REFERENCE_PROVIDER='1586c6d7b47770edf0972b4e6b36e564c0abf57d5bfad5f86465339064294bc6'
NAMES=tuple('fs/project/engine/cpu/tcg/'+n for n in ('arm_snapshot.c','arm_snapshot_numeric.inc'))
ADDITION=NAMES[1]


def before(root,payloads,name):
    file=child(root,name)
    if name==ADDITION:
        assert name not in payloads and not file.exists(),'numeric addition shadows existing source'
        return b''
    return payloads[name] if name in payloads else file.read_bytes()


def load(root,recipe,manifest):
    assert sha(manifest)==PROFILE_SHA256,'unreviewed numeric CPU profile'
    data=json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data)=={'version','kind','baseRecipeSha256','baseUpdate','baseUpdateSha256','referenceProviderSha256',
        'referenceBuildSha256','referenceFunctionalSha256','referencePerformanceSha256','updates'}
    assert data['version']==7 and data['kind']==KIND and recipe['version']==8
    assert sha(root/'recipe.json')==data['baseRecipeSha256'] and data['referenceProviderSha256']==REFERENCE_PROVIDER
    base=child(manifest.parent,data['baseUpdate']);assert sha(base)==data['baseUpdateSha256']==BASE_UPDATE
    inherited=parent_load(root,recipe,base);assert inherited['data']['version']==6
    result=dict(inherited['payloads']);inputs=dict(inherited['inputs'])
    inputs[str(manifest)]=sha(manifest);inputs[str(Path(__file__).resolve())]=sha(__file__)
    assert set(data['updates'])==set(NAMES)
    for name,row in data['updates'].items():
        assert set(row)=={'beforeSha256','afterSha256','payload','payloadSha256'}
        original=before(root,result,name);assert hashlib.sha256(original).hexdigest()==row['beforeSha256'],name
        payload=child(manifest.parent,row['payload']);assert sha(payload)==row['payloadSha256']
        updated=apply(original,json.loads(payload.read_text(encoding='utf-8')))
        assert hashlib.sha256(updated).hexdigest()==row['afterSha256'],name
        result[name]=updated;inputs[str(payload)]=sha(payload)
    assert len(result)==37
    return dict(data=data,payloads=result,inputs=inputs,identity=dict(kind=KIND,baseRecipeSha256=data['baseRecipeSha256'],ownedUpdateSha256=sha(manifest)))


def prepare(a):
    root=a.packet.resolve();recipe=packet(root);base=a.base_update.resolve();assert sha(base)==BASE_UPDATE
    inherited=parent_load(root,recipe,base)
    reports={n:json.loads(getattr(a,n).read_text()) for n in ('build','functional','performance')}
    assert all(r['passed'] for r in reports.values())
    assert reports['functional']['functionalProcesses']==470 and reports['functional']['negativeControls']==2
    assert reports['functional']['syntheticCpuProcesses']==146 and reports['functional']['syntheticCpuStatesPerProcess']==16
    assert reports['performance']['measuredWindows']==300 and reports['performance']['profileProcesses']==24
    assert reports['build']['metadata']['fast']==reports['build']['metadata']['reference'] and reports['build']['fastHasNoDiagnosticCheck']
    for report in reports.values():
        for group in ('inputs','generated','artifacts','closures'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    project=Path(__file__).resolve().parents[3];source=project/'engine/cpu/tcg/arm_snapshot.c';numeric=source.with_name('arm_snapshot_numeric.inc')
    assert sha(numeric)==reports['build']['inputs'][str(numeric)]
    expanded=source.read_text().replace('#include "arm_snapshot_numeric.inc"',numeric.read_text().rstrip('\n'))
    measured=Path(reports['build']['providers']['fast']).with_name('arm_snapshot.c')
    assert expanded.encode('utf-8')==measured.read_bytes(),'product source differs from measured numeric candidate'
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);destination=out/'base';destination.mkdir()
    shutil.copy2(base,destination/'owned-update.json')
    for file in inherited['inputs']:
        file=Path(file)
        if file==base or not file.is_relative_to(base.parent):continue
        target=child(destination,file.relative_to(base.parent));target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(file,target)
    updates={}
    for index,name in enumerate(sorted(NAMES)):
        original=before(root,inherited['payloads'],name);source=project/Path(name).relative_to('fs/project')
        after=source.read_bytes();first=original.decode('utf-8');second=after.decode('utf-8')
        normalize='\r\n' in first and '\r\n' not in second
        if normalize:first=first.replace('\r\n','\n')
        edits=[[i,j,second[k:l]] for tag,i,j,k,l in difflib.SequenceMatcher(None,first,second,autojunk=False).get_opcodes() if tag!='equal']
        delta=dict(normalizeNewlines=normalize,edits=edits);assert apply(original,delta)==after
        payload=out/('delta-'+str(index)+'.json');save(payload,delta)
        updates[name]=dict(beforeSha256=hashlib.sha256(original).hexdigest(),afterSha256=sha(source),payload=payload.name,payloadSha256=sha(payload))
    manifest=out/'owned-update.json'
    save(manifest,dict(version=7,kind=KIND,baseRecipeSha256=sha(root/'recipe.json'),baseUpdate='base/owned-update.json',baseUpdateSha256=BASE_UPDATE,
        referenceProviderSha256=REFERENCE_PROVIDER,referenceBuildSha256=sha(a.build),referenceFunctionalSha256=sha(a.functional),
        referencePerformanceSha256=sha(a.performance),updates=updates))
    print(json.dumps(dict(passed=True,sha256=sha(manifest),updates=2,totalPayloads=37)))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','base-update','build','functional','performance','output'):p.add_argument('--'+name,type=Path,required=True)
    prepare(p.parse_args())


if __name__=='__main__':main()
