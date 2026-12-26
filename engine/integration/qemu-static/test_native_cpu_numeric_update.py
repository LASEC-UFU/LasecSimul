"""Refuse modified v7 recipes/payloads before any native compilation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
from native_packet_sdk import packet,sha,save
from native_owned_update import load
from native_owned_bundle import inventory


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','update','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.packet.resolve();manifest=a.update.resolve();recipe=packet(root)
    accepted=load(root,recipe,manifest);assert accepted['data']['version']==7 and len(accepted['payloads'])==37
    before=inventory(manifest.parent);out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file):sha(file) for file in (root/'recipe.json',manifest,Path(__file__).resolve())};cases=[]
    for kind in ('manifest','patch','base-manifest','base-payload','escape','rehashed-patch','addition-payload'):
        copy=out/kind;shutil.copytree(manifest.parent,copy);file=copy/'owned-update.json'
        data=json.loads(file.read_text());first=next(iter(data['updates'].values()))
        if kind=='manifest':data['referenceProviderSha256']='0'*64;save(file,data)
        elif kind=='addition-payload':
            row=data['updates']['fs/project/engine/cpu/tcg/arm_snapshot_numeric.inc']
            payload=copy/row['payload'];payload.write_bytes(payload.read_bytes()+b' ')
        elif kind=='patch':
            payload=copy/first['payload'];payload.write_bytes(payload.read_bytes()+b' ')
        elif kind=='base-manifest':
            parent=copy/data['baseUpdate'];parent.write_bytes(parent.read_bytes()+b' ')
        elif kind=='base-payload':
            parent=copy/data['baseUpdate'];ancestor=json.loads(parent.read_text())
            payload=parent.parent/next(iter(ancestor['updates'].values()))['payload']
            payload.write_bytes(payload.read_bytes()+b' ')
        elif kind=='escape':first['payload']='../outside.json';save(file,data)
        else:
            payload=copy/first['payload'];save(payload,dict(normalizeNewlines=False,edits=[[0,0,'/* unreviewed */\n']]))
            first['payloadSha256']=sha(payload);first['afterSha256']=hashlib.sha256(b'changed').hexdigest();save(file,data)
        refused=False
        try:load(root,recipe,file)
        except AssertionError as error:refused=True;reason=str(error) or 'integrity assertion'
        assert refused,kind;cases.append(dict(name=kind,rejected=True,reason=reason))
    shadow=out/'shadow-packet';shutil.copytree(root,shadow)
    added=shadow/'fs/project/engine/cpu/tcg/arm_snapshot_numeric.inc';added.parent.mkdir(parents=True,exist_ok=True);added.write_text('shadow\n')
    refused=False
    try:load(shadow,packet(shadow),manifest)
    except AssertionError as error:
        refused='numeric addition shadows existing source' in str(error);reason=str(error)
    assert refused;cases.append(dict(name='addition-shadows-source',rejected=True,reason=reason))
    assert len(cases)==8 and inventory(manifest.parent)==before and len(load(root,recipe,manifest)['payloads'])==37
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,cases=cases,negativeControls=8,compilerInvoked=False,acceptedProfileUnchanged=True))
    print(json.dumps(dict(passed=True,negativeControls=8,compilerInvoked=False)))

if __name__=='__main__':main()
