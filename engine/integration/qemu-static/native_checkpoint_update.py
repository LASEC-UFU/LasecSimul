"""Closed checkpoint overlay for the existing v8 native reconstruction recipe.
Only reviewed insertions/replacements are stored, not external source bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import json
from pathlib import Path
import shlex
import shutil
from native_packet_sdk import sha,save,child,substitute,packet

KIND='arm-public-checkpoint-helper-v4'
BASE_UPDATE='fdcebb970838fe6f3116c8dba7ff475b90bbbb5034b8b65a84a252dc77c4faae'
PROFILE_SHA256='872f82aae5032e5595d3620ef559e1028e088cfc2be8d86a05979113b1dee3e4'


def apply(original,delta):
    assert set(delta)=={'normalizeNewlines','edits'} and type(delta['normalizeNewlines']) is bool
    text=original.decode('utf-8') if original is not None else ''
    if delta['normalizeNewlines']:text=text.replace('\r\n','\n')
    cursor=0;result=[]
    for edit in delta['edits']:
        assert len(edit)==3
        start,end,insert=edit
        assert type(start) is int and type(end) is int and cursor<=start<=end<=len(text) and isinstance(insert,str)
        result.extend((text[cursor:start],insert));cursor=end
    result.append(text[cursor:]);return ''.join(result).encode('utf-8')


def load(root,recipe,manifest):
    from native_owned_update import load as base_load
    assert sha(manifest)==PROFILE_SHA256,'unreviewed checkpoint profile'
    data=json.loads(manifest.read_text(encoding='utf-8'))
    assert set(data)=={'version','kind','baseRecipeSha256','baseUpdate','baseUpdateSha256','referenceCampaignSha256','referenceProviderSha256','updates'}
    assert data['version']==4 and data['kind']==KIND and recipe['version']==8
    assert sha(root/'recipe.json')==data['baseRecipeSha256']
    base=child(manifest.parent,data['baseUpdate']);assert sha(base)==data['baseUpdateSha256']==BASE_UPDATE
    inherited=base_load(root,recipe,base)
    assert inherited['data']['version']==3
    result=dict(inherited['payloads']);inputs=dict(inherited['inputs'])
    inputs[str(manifest)]=sha(manifest);inputs[str(Path(__file__).resolve())]=sha(__file__)
    for name,row in data['updates'].items():
        assert set(row)=={'beforeSha256','afterSha256','payload','payloadSha256'}
        child(root,name)
        original=result.get(name)
        if original is None and name in recipe['files']:original=child(root,name).read_bytes()
        import hashlib
        assert (hashlib.sha256(original).hexdigest() if original is not None else None)==row['beforeSha256'],name
        payload=child(manifest.parent,row['payload']);assert sha(payload)==row['payloadSha256']
        output=apply(original,json.loads(payload.read_text(encoding='utf-8')))
        assert hashlib.sha256(output).hexdigest()==row['afterSha256'],name
        result[name]=output;inputs[str(payload)]=sha(payload)
    identity=dict(kind=KIND,baseRecipeSha256=data['baseRecipeSha256'],ownedUpdateSha256=sha(manifest))
    return dict(data=data,payloads=result,inputs=inputs,identity=identity)


def prepare(a):
    from native_owned_update import load as base_load
    from test_context_retirement import verify
    import hashlib
    root=a.packet.resolve();recipe=packet(root);base=a.base_update.resolve()
    assert sha(base)==BASE_UPDATE
    owned=base_load(root,recipe,base)
    native=json.loads(a.native.read_text(encoding='utf-8'));verify(native)
    assert native['ownedUpdate']['ownedUpdateSha256']==BASE_UPDATE
    accepted=json.loads(a.campaign.read_text(encoding='utf-8'))
    assert accepted['passed'] and accepted['withoutTestHooks'] and accepted['functionalProcesses']==192
    for group in ('inputs','generated','artifacts','closures'):
        for name,digest in accepted[group].items():assert sha(name)==digest,name
    output=a.output.resolve();output.mkdir(parents=True,exist_ok=False)
    # Preserve the validated inherited profile with its exact relative layout.
    target=output/'base';target.mkdir();shutil.copy2(base,target/'owned-update.json')
    for name in owned['inputs']:
        f=Path(name)
        if f==base or not f.is_relative_to(base.parent):continue
        dest=child(target,f.relative_to(base.parent));dest.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(f,dest)
    source_root=a.native.resolve().parent/'source'
    normalize=lambda text:substitute(substitute(substitute(text,source_root,'@@SOURCE@@'),a.native.resolve().parent,'@@OUTPUT@@'),Path(native['sdkRoot']),'@@SDK@@')
    objects=shlex.split((a.campaign.resolve().parent/'normal/objects.rsp').read_text(encoding='utf-8'))
    composition={Path(f).name.removesuffix('.obj'):Path(f).with_suffix('') for f in objects if Path(f).name.endswith('.c.obj')}
    assert len(composition)==8,composition
    candidates={};witnesses={}
    for file,digest in accepted['inputs'].items():
        if file.endswith('report.json'):
            reference=json.loads(Path(file).read_text(encoding='utf-8'))
            witnesses.update(reference.get('generated',{}))
    witnesses.update(accepted['generated'])
    for row in native['commands']:
        cmd=row['command']
        if '-c' not in cmd:continue
        original=Path(cmd[cmd.index('-c')+1]);original=original if original.is_absolute() else (Path(row['cwd'])/original).resolve()
        if original.name not in composition:continue
        composed=composition[original.name];assert sha(composed)==witnesses[str(composed)],composed
        name='fs/'+original.relative_to(source_root).as_posix()
        candidates[name]=normalize(composed.read_text(encoding='utf-8')).encode('utf-8')
    assert len(candidates)==8
    normal=a.campaign.resolve().parent/'normal'
    for file in normal.rglob('*'):
        if file.suffix not in ('.h','.inc'):continue
        assert sha(file)==accepted['generated'][str(file)]
        rel=file.relative_to(normal)
        name='fs/project/engine/cpu/'+('include/' if rel.parts[0]=='lqemu' else 'tcg/')+rel.as_posix()
        candidates[name]=normalize(file.read_text(encoding='utf-8')).encode('utf-8')
    # Native QEMU units do not all search the project TCG include directory.
    # Make the new private includes explicit inside the relocated source tree.
    private=[file.relative_to(normal) for file in normal.rglob('*') if file.suffix in ('.h','.inc')]
    for name in tuple(candidates):
        if not name.startswith('fs/native/') or not name.endswith('.c'):continue
        for rel in private:
            directory='include/' if rel.parts[0]=='lqemu' else 'tcg/'
            old=('#include "'+rel.as_posix()+'"').encode()
            new=('#include "@@SOURCE@@/project/engine/cpu/'+directory+rel.as_posix()+'"').encode()
            candidates[name]=candidates[name].replace(old,new)
    definition=next(Path(f) for f in accepted['inputs'] if Path(f).name=='arm_checked_checkpoint.def')
    candidates['fs/native/arm-frequency-library/checked-arm.def']=definition.read_bytes()
    updates={}
    for index,(name,after) in enumerate(sorted(candidates.items())):
        before=owned['payloads'].get(name)
        if before is None and name in recipe['files']:before=child(root,name).read_bytes()
        if before==after:continue
        first=before.decode('utf-8') if before is not None else '';second=after.decode('utf-8')
        normalize_newlines='\r\n' in first and '\r\n' not in second
        if normalize_newlines:first=first.replace('\r\n','\n')
        assert not any(value in second for value in ('LQEMU_TEST_','tcg-arm-checkpoint-hook','tcg-active-systick-hook','tcg-clock-reservation-hook'))
        left=first.splitlines(keepends=True);right=second.splitlines(keepends=True)
        offsets=[0]
        for line in left:offsets.append(offsets[-1]+len(line))
        edits=[[offsets[i],offsets[j],''.join(right[k:l])] for op,i,j,k,l in difflib.SequenceMatcher(None,left,right,autojunk=False).get_opcodes() if op!='equal']
        delta={'normalizeNewlines':normalize_newlines,'edits':edits};assert apply(before,delta)==after
        relative='patches/%02d.json'%index
        file=child(output,relative);file.parent.mkdir(parents=True,exist_ok=True);save(file,delta)
        updates[name]=dict(beforeSha256=hashlib.sha256(before).hexdigest() if before is not None else None,
            afterSha256=hashlib.sha256(after).hexdigest(),payload=relative,payloadSha256=sha(file))
    provider=a.campaign.resolve().parent/'normal/checkpoint-api.dll'
    save(output/'owned-update.json',dict(version=4,kind=KIND,baseRecipeSha256=sha(root/'recipe.json'),baseUpdate='base/owned-update.json',
        baseUpdateSha256=BASE_UPDATE,referenceCampaignSha256=sha(a.campaign),referenceProviderSha256=sha(provider),updates=updates))
    print(json.dumps(dict(prepared=True,validated=False,updates=len(updates),profileSha256=sha(output/'owned-update.json'))))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','base-update','native','campaign','output'):p.add_argument('--'+name,type=Path,required=True)
    prepare(p.parse_args())


if __name__=='__main__':main()
