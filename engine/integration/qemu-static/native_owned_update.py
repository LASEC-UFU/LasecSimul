# SPDX-License-Identifier: GPL-3.0-or-later
"""Bind reviewed ARM recovery, cache and work-queue changes to a v8 packet."""
import argparse
import hashlib
import json
import re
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
ADMISSION_PROVIDER='e8ce2983111a061b912a36a24ab60ba9064fcea1d03dbf05f2c60660b1d7f71b'
ADMISSION_KIND='arm-service-recovery-cache64-workguard-admission-v3'
# Closed reviewed delta: four replacements, four additions, one pinned export
# definition. Hashes identify the accepted per-instance capability campaign.
ADMISSION_FILES={
 'fs/project/engine/cpu/tcg/host_io.c':('c1485c6011973880fc49845358dce5ded90a1424718f48ef679f82f96cf9f45b','e63d6e587d3b0a46b2d471c1d73a1cb110a7ca383289a1edde75964707e6f062'),
 'fs/project/engine/cpu/tcg/arm_instance.c':('9bfc0050894a51217139e9b983f2440253783382bad1281676d413ea64543b37','4dd0b4f27e5b97a3c05183e12ebc0c21313cdaed33b0008305ab3308a29ccc40'),
 'fs/project/engine/cpu/tcg/arm_engine.c':('a1145ce72f76a29c9f7d6b33757aea0d28631d3c3d15e2eb3c81af2187bbf4ec','394949e1a39de00531fa4e0dcdd543fa07e49f614eb269a6e3606b83dc2f8732'),
 'fs/project/engine/cpu/tcg/arm_service_cpu.inc':('4fd6ce61c0fba38562f4edf2cd60bad4251142d3afb19650335e62d4facba3c7','03f001b3853c9e0bdb3be31a94f031f598fe098ebd27d0128344be047be5a59b'),
 'fs/project/engine/cpu/tcg/io_admission.h':(None,'9eef97fdcf7dc6f8620e8236587ab09483c44db2718782f2707e02b40da59a4f'),
 'fs/project/engine/cpu/tcg/io_admission.inc':(None,'bbd8feea928b7992cce5758c147fd2ae839beb1fd57871e67f17a4bb249152ae'),
 'fs/project/engine/cpu/tcg/arm_io_admission.h':(None,'31a6ba099b1dca44c31d0185814b2c85fdb344dbb6983fca3c1dbf9c6f987538'),
 'fs/project/engine/cpu/include/lqemu/cpu_io_admission.h':(None,'f074d188cdd43b2f65a291e8e100c983f67bb1f52cb6cc732f8b97834157ce31'),
 'fs/native/arm-frequency-library/checked-arm.def':('25b8609af0d30ff15fa25fabab0caad350340f56dbaf37aa30bf3d13231f5bcd','8f470caa9a003d2f354f8ac8c37f06df43ce81450126be227a47e5b0886d772c')}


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
    if data.get('kind')=='arm-public-checkpoint-direct-plan-v10':
        from native_direct_checkpoint_update import load as direct_load
        return direct_load(root,recipe,manifest)
    if data.get('kind')=='arm-public-checkpoint-shared-view-v9':
        from native_snapshot_view_update import load as view_load
        return view_load(root,recipe,manifest)
    if data.get('kind')=='arm-unit-grant-tb-hint-v8':
        from native_unit_tb_update import load as unit_tb_load
        return unit_tb_load(root,recipe,manifest)
    if data.get('kind')=='arm-public-checkpoint-cpu-numeric-v7':
        from native_cpu_numeric_update import load as numeric_load
        return numeric_load(root,recipe,manifest)
    if data.get('kind')=='arm-public-checkpoint-nvic-v6':
        from native_nvic_snapshot_update import load as nvic_load
        return nvic_load(root,recipe,manifest)
    if data.get('kind')=='arm-public-checkpoint-single-capture-v5':
        from native_single_capture_update import load as single_capture_load
        return single_capture_load(root,recipe,manifest)
    if data.get('kind')=='arm-public-checkpoint-helper-v4':
        from native_checkpoint_update import load as checkpoint_load
        return checkpoint_load(root,recipe,manifest)
    fields={'version','kind','baseRecipeSha256','referenceProviderSha256','referenceNativeReportSha256','updates'}
    admission=data['kind']==ADMISSION_KIND
    if admission:fields|={'admissionReferenceProviderSha256','admissionReferenceNativeReportSha256'}
    assert set(data)==fields
    assert recipe['version']==8
    sources=dict(REFERENCE_SOURCES)
    if data['kind']=='arm-service-recovery-cache64-workguard-v2' or admission:
        assert data['version']==(3 if admission else 2);sources['arm_slice.c']=WORK_REFERENCE
    else:assert data['version']==1 and data['kind']=='arm-service-recovery-cache64-v1'
    assert data['referenceProviderSha256']==REFERENCE_PROVIDER
    assert data['baseRecipeSha256']==sha(root/'recipe.json')
    names=tuple('fs/project/engine/cpu/tcg/'+name for name in sources)
    if admission:
        assert data['admissionReferenceProviderSha256']==ADMISSION_PROVIDER
        assert re.fullmatch('[0-9a-f]{64}',data['admissionReferenceNativeReportSha256'])
        names+=tuple(ADMISSION_FILES)
    assert set(data['updates'])==set(names)
    result={};inputs={str(manifest):sha(manifest),str(Path(__file__).resolve()):sha(__file__)}
    for name in names:
        row=data['updates'][name]
        assert set(row)=={'beforeSha256','referencePayload','referenceSha256','payload','afterSha256'}
        payload=child(manifest.parent,row['payload'])
        if name in ADMISSION_FILES:
            before,after=ADMISSION_FILES[name]
            assert row['beforeSha256']==before and row['afterSha256']==after and sha(payload)==after,'unreviewed admission payload'
            if before is None:
                assert name not in recipe['files'] and row['referencePayload'] is None and row['referenceSha256'] is None
            else:
                original=child(root,name);reference=child(manifest.parent,row['referencePayload'])
                assert before==recipe['files'][name]['templateSha256']==sha(original)==row['referenceSha256']==sha(reference)
                inputs[str(reference)]=sha(reference)
            result[name]=payload.read_bytes();inputs[str(payload)]=sha(payload);continue
        original=child(root,name);reference=child(manifest.parent,row['referencePayload'])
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
    if args.cpu_work_guard or args.io_admission:sources['arm_slice.c']=WORK_REFERENCE
    for name in ('fs/project/engine/cpu/tcg/'+name for name in sources):
        old=child(root,name);own=repo/Path(name).relative_to('fs/project')
        ref=next(Path(file) for file in native['sourceHashes'] if Path(file).name==Path(name).name)
        assert sha(ref)==sources[Path(name).name]
        raw=updated(ref.read_bytes(),Path(name).name);assert raw==own.read_bytes(),'working source differs from reviewed cache profile'
        relative='payload/'+Path(name).name;target=child(out,relative);target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(raw)
        refrelative='reference/'+Path(name).name;reference=child(out,refrelative);reference.parent.mkdir(parents=True,exist_ok=True);reference.write_bytes(ref.read_bytes())
        rows[name]=dict(beforeSha256=sha(old),referencePayload=refrelative,referenceSha256=sha(ref),payload=relative,afterSha256=sha(target));inputs[str(own)]=sha(own)
    version,kind=(2,'arm-service-recovery-cache64-workguard-v2') if args.cpu_work_guard else (1,'arm-service-recovery-cache64-v1')
    extra={}
    if args.io_admission:
        assert args.admission_native is not None,'--io-admission requires --admission-native'
        accepted=json.loads(args.admission_native.read_text());verify(accepted)
        assert accepted['passed'] and accepted['providerSha256']==ADMISSION_PROVIDER and accepted['exportOrdinalsPreserved']
        inputs[str(args.admission_native.resolve())]=sha(args.admission_native)
        for name,(before,after) in ADMISSION_FILES.items():
            own=repo/'engine/cpu/tcg/arm_checked_admission.def' if name.endswith('.def') else repo/Path(name).relative_to('fs/project')
            assert sha(own)==after,'working admission source differs from reviewed profile'
            relative='payload/'+str(Path(name).relative_to('fs')).replace('\\','/');target=child(out,relative);target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(own.read_bytes())
            refrelative=None
            if before is not None:
                original=child(root,name);assert sha(original)==before
                refrelative='reference/'+str(Path(name).relative_to('fs')).replace('\\','/')
                reference=child(out,refrelative);reference.parent.mkdir(parents=True,exist_ok=True);reference.write_bytes(original.read_bytes())
            rows[name]=dict(beforeSha256=before,referencePayload=refrelative,referenceSha256=before,payload=relative,afterSha256=after);inputs[str(own)]=after
        version,kind=3,ADMISSION_KIND
        extra=dict(admissionReferenceProviderSha256=ADMISSION_PROVIDER,admissionReferenceNativeReportSha256=sha(args.admission_native))
    manifest=out/'owned-update.json';save(manifest,dict(version=version,kind=kind,baseRecipeSha256=sha(root/'recipe.json'),referenceProviderSha256=REFERENCE_PROVIDER,referenceNativeReportSha256=sha(args.reference_native),updates=rows,**extra))
    accepted=load(root,recipe,manifest)
    save(out/'report.json',dict(passed=True,inputs=inputs,manifest=str(manifest),manifestSha256=sha(manifest),identity=accepted['identity'],
        updates=rows,basePacketChanged=False,baseRecipeVersion=8,sourceBodiesAreOwned=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,updates=len(rows),manifestSha256=sha(manifest))))


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--packet',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--reference-native',type=Path,required=True)
    p.add_argument('--cpu-work-guard',action='store_true',help='Bind the reviewed fifth source with atomic empty-work admission')
    p.add_argument('--io-admission',action='store_true',help='Bind the reviewed capability and pinned 204-export definition; includes the work guard')
    p.add_argument('--admission-native',type=Path,help='Accepted typed per-instance admission reference report')
    prepare(p.parse_args())


if __name__=='__main__':main()
