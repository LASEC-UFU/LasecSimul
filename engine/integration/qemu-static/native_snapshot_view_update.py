"""Closed shared-envelope decoder update over the ARM v8 owned-source profile.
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
from native_unit_tb_update import load as parent_load,PROFILE_SHA256 as BASE_UPDATE

KIND='arm-public-checkpoint-shared-view-v9'
PROFILE_SHA256='8e74626661dec621b6bf207a1b52bd360d6d81b4a6e7483df6f3dc3be6ca64ab'
REFERENCE_PROVIDER='2581cc0caedc0e040a8418d2de146d5a6d856c5f37efcf43409d761a72abb403'
NAMES=tuple('fs/project/engine/cpu/tcg/'+name for name in
    ('arm_snapshot_internal.h','arm_snapshot_cpu.c','arm_snapshot_controllers.c','arm_snapshot_state.c'))


def load(root,recipe,manifest):
    assert sha(manifest)==PROFILE_SHA256,'unreviewed shared-view profile'
    data=json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data)=={'version','kind','baseRecipeSha256','baseUpdate','baseUpdateSha256','referenceProviderSha256','experiment','updates'}
    assert data['version']==9 and recipe['version']==8 and data['kind']==KIND
    assert data['baseRecipeSha256']==sha(root/'recipe.json') and data['referenceProviderSha256']==REFERENCE_PROVIDER
    assert set(data['experiment'])=={'build','functionalFast','functionalDiagnostic','performance','controls'}
    assert all(isinstance(value,str) and len(value)==64 for value in data['experiment'].values())
    base=child(manifest.parent,data['baseUpdate']);assert sha(base)==data['baseUpdateSha256']==BASE_UPDATE
    inherited=parent_load(root,recipe,base);assert inherited['data']['version']==8 and len(inherited['payloads'])==37
    result=dict(inherited['payloads']);inputs=dict(inherited['inputs'])
    inputs[str(manifest)]=sha(manifest);inputs[str(Path(__file__).resolve())]=sha(__file__)
    assert set(data['updates'])==set(NAMES)
    for name,row in data['updates'].items():
        assert set(row)=={'beforeSha256','afterSha256','payload','payloadSha256'}
        before=result[name] if name in result else child(root,name).read_bytes()
        assert hashlib.sha256(before).hexdigest()==row['beforeSha256']
        payload=child(manifest.parent,row['payload']);assert sha(payload)==row['payloadSha256']
        after=apply(before,json.loads(payload.read_text(encoding='utf-8')))
        assert hashlib.sha256(after).hexdigest()==row['afterSha256'];result[name]=after;inputs[str(payload)]=sha(payload)
    assert len(result)==40
    return dict(data=data,payloads=result,inputs=inputs,
        identity=dict(kind=KIND,baseRecipeSha256=data['baseRecipeSha256'],ownedUpdateSha256=sha(manifest)))


def prepare(args):
    root=args.packet.resolve();recipe=packet(root);base=args.base_update.resolve()
    assert sha(base)==BASE_UPDATE
    inherited=parent_load(root,recipe,base)
    paths={name:getattr(args,name.replace('-','_')).resolve() for name in
        ('build','functional-fast','functional-diagnostic','performance','controls')}
    reports={name:json.loads(file.read_text()) for name,file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    assert reports['controls']['negativeControls']==2 and reports['controls']['functionalProcesses']==464
    for name in ('functional-fast','functional-diagnostic'):
        assert reports[name]['functionalProcesses']==232 and reports[name]['publicAbiProcesses']==8
        for group in ('inputs','artifacts'):
            for file,digest in reports[name][group].items():assert sha(file)==digest,file
    assert reports['performance']['throughputWindows']==84 and reports['performance']['fullStateAndRamEqual']
    for report in (reports['build'],reports['performance'],reports['controls']):
        for group in ('inputs','generated','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);destination=out/'base';destination.mkdir()
    shutil.copy2(base,destination/'owned-update.json')
    for file in inherited['inputs']:
        file=Path(file)
        if file==base or not file.is_relative_to(base.parent):continue
        target=child(destination,file.relative_to(base.parent));target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(file,target)
    project=Path(__file__).resolve().parents[3];updates={}
    for index,name in enumerate(NAMES):
        file=project/Path(name).relative_to('fs/project');after=file.read_bytes()
        if file.suffix=='.c':
            measured=next(Path(path) for path in reports['build']['generated'] if Path(path).name==file.name and Path(path).parent.name=='fast')
            lines=measured.read_text().splitlines(keepends=True)
            include=[line for line in lines if line.startswith('#include "') and line.rstrip().endswith('/view-internal.h"')]
            assert len(include)==1 and after==''.join(line for line in lines if line not in include).encode(),file
        before=inherited['payloads'][name] if name in inherited['payloads'] else child(root,name).read_bytes()
        first,second=before.decode(),after.decode()
        delta=dict(normalizeNewlines=False,edits=[[i,j,second[k:l]] for tag,i,j,k,l in
            difflib.SequenceMatcher(None,first,second,autojunk=False).get_opcodes() if tag!='equal'])
        assert apply(before,delta)==after
        payload=out/(str(index)+'.json');save(payload,delta)
        updates[name]=dict(beforeSha256=hashlib.sha256(before).hexdigest(),afterSha256=hashlib.sha256(after).hexdigest(),
            payload=payload.name,payloadSha256=sha(payload))
    keys={'build':'build','functional-fast':'functionalFast','functional-diagnostic':'functionalDiagnostic','performance':'performance','controls':'controls'}
    profile=out/'owned-update.json'
    save(profile,dict(version=9,kind=KIND,baseRecipeSha256=sha(root/'recipe.json'),baseUpdate='base/owned-update.json',
        baseUpdateSha256=BASE_UPDATE,referenceProviderSha256=REFERENCE_PROVIDER,
        experiment={keys[name]:sha(path) for name,path in paths.items()},updates=updates))
    print(json.dumps(dict(passed=True,sha256=sha(profile),updates=4,totalPayloads=40)))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','base-update','build','functional-fast','functional-diagnostic','performance','controls','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    prepare(parser.parse_args())
