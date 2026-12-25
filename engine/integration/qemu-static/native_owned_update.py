# SPDX-License-Identifier: GPL-3.0-or-later
"""Bind reviewed ARM recovery, cache and work-queue changes to a v8 packet."""
import argparse
import hashlib
import json
from pathlib import Path
from native_packet_sdk import packet,child,sha,save

REFERENCE_PROVIDER='6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb'
REFERENCE_SOURCES={
    'arm_core.c':'aba889d6c5d5a73b54188611e2b0a543f3745707b83ac7e804105cf658c1a565',
    'arm_runtime.c':'2a513389e082b3233734ab1e65d3cb8464c27621e93312d26b65d85cf22971bd',
    'arm_service.h':'e0a344d055f56af727704e8628b8daef70d7f78d723d9a4762dd6a9e0d47660f',
    'arm_service.inc':'35027e57e69cc77403ac9a00001992fd3c896921e822b75eb8a7489f8ebe0953'}
NAMES=tuple('fs/project/engine/cpu/tcg/'+name for name in REFERENCE_SOURCES)
WORK_REFERENCE='040215366d89d8fb60cbed672f5a81df9ab5527887757da253dbc083230c3a21'
WORK_NAME='fs/project/engine/cpu/tcg/arm_slice.c'
WORK_OLD=b'''    bql_lock();
    process_queued_cpu_work(cpu);
    bql_unlock();'''
WORK_NEW=b'''    if (!cpu_work_list_empty(cpu)) {
        bql_lock();
        process_queued_cpu_work(cpu);
        bql_unlock();
    }'''
OLD=b'"tcg,thread=single"'
NEW=b'"tcg,thread=single,tb-size=64"'


def updated(raw,name):
    if name=='arm_slice.c':
        raw=raw.replace(b'\r\n',b'\n');assert raw.count(WORK_OLD)==1
        return raw.replace(WORK_OLD,WORK_NEW)
    if name not in ('arm_runtime.c','arm_service.inc'):return raw
    raw=raw.replace(b'\r\n',b'\n')
    assert raw.count(OLD)==1,'cache update needs one original accelerator argument'
    return raw.replace(OLD,NEW)


def load(root,recipe,manifest):
    root=root.resolve();manifest=manifest.resolve();data=json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data)=={'version','kind','baseRecipeSha256','referenceProviderSha256','referenceNativeReportSha256','updates'}
    assert recipe['version']==8
    sources=dict(REFERENCE_SOURCES)
    if data['kind']=='arm-service-recovery-cache64-workguard-v2':
        assert data['version']==2;sources['arm_slice.c']=WORK_REFERENCE
    else:assert data['version']==1 and data['kind']=='arm-service-recovery-cache64-v1'
    assert data['referenceProviderSha256']==REFERENCE_PROVIDER
    assert data['baseRecipeSha256']==sha(root/'recipe.json')
    names=tuple('fs/project/engine/cpu/tcg/'+name for name in sources)
    assert set(data['updates'])==set(names)
    result={};inputs={str(manifest):sha(manifest),str(Path(__file__).resolve()):sha(__file__)}
    for name in names:
        row=data['updates'][name]
        assert set(row)=={'beforeSha256','referencePayload','referenceSha256','payload','afterSha256'}
        original=child(root,name);payload=child(manifest.parent,row['payload'])
        reference=child(manifest.parent,row['referencePayload'])
        assert row['beforeSha256']==recipe['files'][name]['templateSha256']==sha(original)
        assert sha(reference)==row['referenceSha256']==sources[Path(name).name]
        assert sha(payload)==row['afterSha256']
        raw=payload.read_bytes();assert raw==updated(reference.read_bytes(),Path(name).name),'unreviewed own-source delta'
        result[name]=raw;inputs[str(payload)]=sha(payload);inputs[str(reference)]=sha(reference)
    identity=dict(kind=data['kind'],baseRecipeSha256=data['baseRecipeSha256'],ownedUpdateSha256=sha(manifest))
    return dict(data=data,payloads=result,inputs=inputs,identity=identity)


def prepare(args):
    root=args.packet.resolve();recipe=packet(root);assert recipe['version']==8
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);repo=Path(__file__).resolve().parents[3]
    rows={};inputs={str(root/'recipe.json'):sha(root/'recipe.json'),str(Path(__file__).resolve()):sha(__file__)}
    from test_context_retirement import verify
    native=json.loads(args.reference_native.read_text());assert native['providerSha256']==REFERENCE_PROVIDER;verify(native)
    inputs[str(args.reference_native.resolve())]=sha(args.reference_native)
    sources=dict(REFERENCE_SOURCES)
    if args.cpu_work_guard:sources['arm_slice.c']=WORK_REFERENCE
    for name in ('fs/project/engine/cpu/tcg/'+name for name in sources):
        old=child(root,name);own=repo/Path(name).relative_to('fs/project')
        ref=next(Path(file) for file in native['sourceHashes'] if Path(file).name==Path(name).name)
        assert sha(ref)==sources[Path(name).name]
        raw=updated(ref.read_bytes(),Path(name).name);assert raw==own.read_bytes(),'working source differs from reviewed cache profile'
        relative='payload/'+Path(name).name;target=child(out,relative);target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(raw)
        refrelative='reference/'+Path(name).name;reference=child(out,refrelative);reference.parent.mkdir(parents=True,exist_ok=True);reference.write_bytes(ref.read_bytes())
        rows[name]=dict(beforeSha256=sha(old),referencePayload=refrelative,referenceSha256=sha(ref),payload=relative,afterSha256=sha(target));inputs[str(own)]=sha(own)
    version,kind=(2,'arm-service-recovery-cache64-workguard-v2') if args.cpu_work_guard else (1,'arm-service-recovery-cache64-v1')
    manifest=out/'owned-update.json';save(manifest,dict(version=version,kind=kind,baseRecipeSha256=sha(root/'recipe.json'),referenceProviderSha256=REFERENCE_PROVIDER,referenceNativeReportSha256=sha(args.reference_native),updates=rows))
    accepted=load(root,recipe,manifest)
    save(out/'report.json',dict(passed=True,inputs=inputs,manifest=str(manifest),manifestSha256=sha(manifest),identity=accepted['identity'],
        updates=rows,basePacketChanged=False,baseRecipeVersion=8,sourceBodiesAreOwned=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,updates=len(rows),manifestSha256=sha(manifest))))


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--packet',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--reference-native',type=Path,required=True)
    p.add_argument('--cpu-work-guard',action='store_true',help='Bind the reviewed fifth source with atomic empty-work admission')
    prepare(p.parse_args())


if __name__=='__main__':main()
