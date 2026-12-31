"""Closed direct-capture and selective rollback update over the ARM v9 profile.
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
from native_snapshot_view_update import load as parent_load,PROFILE_SHA256 as BASE_UPDATE

KIND='arm-public-checkpoint-direct-plan-v10'
PROFILE_SHA256='fdcd008908d45ff43a0528bbe89f9edd0cf5259f24dc3518c32598023c77280c'
FILES=('arm_snapshot.c','arm_snapshot_irq.inc','arm_checkpoint_ptimer.inc','arm_checkpoint.inc',
       'arm_checkpoint_memory.inc','arm_restore_cpu.c','direct_checkpoint_capture.h','direct_checkpoint_capture.inc',
       'direct_checkpoint_compare.inc','direct_checkpoint_irq.inc','direct_checkpoint_ptimer.inc','direct_checkpoint_synthetic.inc')
NAMES=tuple('fs/project/engine/cpu/tcg/'+name for name in FILES)
ADDITIONS={name for name in NAMES if Path(name).name.startswith('direct_checkpoint_')}


def load(root,recipe,manifest):
    assert sha(manifest)==PROFILE_SHA256,'unreviewed direct checkpoint profile'
    data=json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data)=={'version','kind','baseRecipeSha256','baseUpdate','baseUpdateSha256','experiment','updates'}
    assert data['version']==10 and data['kind']==KIND and recipe['version']==8
    assert data['baseRecipeSha256']==sha(root/'recipe.json')
    assert set(data['experiment'])=={'campaign','native','bitmap','sourceIntegration'}
    assert all(isinstance(value,str) and len(value)==64 for value in data['experiment'].values())
    base=child(manifest.parent,data['baseUpdate']);assert sha(base)==data['baseUpdateSha256']==BASE_UPDATE
    inherited=parent_load(root,recipe,base);assert inherited['data']['version']==9 and len(inherited['payloads'])==40
    result=dict(inherited['payloads']);inputs=dict(inherited['inputs'])
    inputs[str(manifest)]=sha(manifest);inputs[str(Path(__file__).resolve())]=sha(__file__)
    assert set(data['updates'])==set(NAMES)
    for name,row in data['updates'].items():
        assert set(row)=={'beforeSha256','afterSha256','payload','payloadSha256'}
        if name in ADDITIONS:
            assert name not in result and not child(root,name).exists(),'direct capture addition shadows an existing source'
            before=b''
        else:before=result[name] if name in result else child(root,name).read_bytes()
        assert hashlib.sha256(before).hexdigest()==row['beforeSha256'],name
        payload=child(manifest.parent,row['payload']);assert sha(payload)==row['payloadSha256']
        after=apply(before,json.loads(payload.read_text(encoding='utf-8')))
        assert hashlib.sha256(after).hexdigest()==row['afterSha256'],name
        result[name]=after;inputs[str(payload)]=sha(payload)
    return dict(data=data,payloads=result,inputs=inputs,
        identity=dict(kind=KIND,baseRecipeSha256=data['baseRecipeSha256'],ownedUpdateSha256=sha(manifest)))


def prepare(args):
    from test_service_api import ROOT
    root=args.packet.resolve();recipe=packet(root);base=args.base_update.resolve();assert sha(base)==BASE_UPDATE
    inherited=parent_load(root,recipe,base)
    paths={name:getattr(args,name).resolve() for name in ('campaign','native','bitmap','integration')}
    reports={name:json.loads(file.read_text()) for name,file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    campaign=reports['campaign'];assert campaign['functionalProcesses']==285 and campaign['timedWindows']==168
    assert campaign['allRamRegistersClockCompared'] and len(campaign['negativeControls'])==2 and not campaign['irqThroughputMeasured']
    assert reports['native']['metadata']['reference']==reports['native']['metadata']['fast']
    assert reports['bitmap']['metadata']['reference']==reports['bitmap']['metadata']['fast']
    for file,digest in campaign['artifacts'].items():assert sha(file)==digest,file
    for name in ('native','bitmap'):
        for group in ('generated','artifacts'):
            for file,digest in reports[name][group].items():assert sha(file)==digest,file
    integrated=reports['integration'];assert integrated['sourceIntegrationOnly'] and integrated['closedSdkUpdatePending']
    for row in integrated['files']:
        assert sha(row['file'])==row['after'],row['file']
        if 'testedSource' in row:assert sha(row['testedSource'])==row['testedSha256']==row['after']
    # Native source-only integration does not by itself approve a new SDK.
    # All 12 source deltas remain individually pinned and replayed below.
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=False)
    destination=output/'base';destination.mkdir();shutil.copy2(base,destination/'owned-update.json')
    for file in inherited['inputs']:
        file=Path(file)
        if file==base or not file.is_relative_to(base.parent):continue
        target=child(destination,file.relative_to(base.parent));target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(file,target)
    updates={}
    for index,name in enumerate(NAMES):
        if name in ADDITIONS:
            assert name not in inherited['payloads'] and not child(root,name).exists();before=b''
        else:before=inherited['payloads'][name] if name in inherited['payloads'] else child(root,name).read_bytes()
        after=(ROOT/Path(name).relative_to('fs/project')).read_bytes()
        first,second=before.decode('utf-8'),after.decode('utf-8')
        delta=dict(normalizeNewlines=False,edits=[[i,j,second[k:l]] for tag,i,j,k,l in
            difflib.SequenceMatcher(None,first,second,autojunk=False).get_opcodes() if tag!='equal'])
        assert apply(before,delta)==after
        payload=output/(str(index)+'.json');save(payload,delta)
        updates[name]=dict(beforeSha256=hashlib.sha256(before).hexdigest(),afterSha256=hashlib.sha256(after).hexdigest(),
            payload=payload.name,payloadSha256=sha(payload))
    manifest=output/'owned-update.json'
    save(manifest,dict(version=10,kind=KIND,baseRecipeSha256=sha(root/'recipe.json'),baseUpdate='base/owned-update.json',
        baseUpdateSha256=BASE_UPDATE,experiment=dict(campaign=sha(paths['campaign']),native=sha(paths['native']),
            bitmap=sha(paths['bitmap']),sourceIntegration=sha(paths['integration'])),updates=updates))
    print(json.dumps(dict(prepared=True,profile=str(manifest),profileSha256=sha(manifest),sourceUpdates=len(set(inherited['payloads'])|set(NAMES)))))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','base-update','campaign','native','bitmap','integration','output'):parser.add_argument('--'+name,type=Path,required=True)
    prepare(parser.parse_args())
