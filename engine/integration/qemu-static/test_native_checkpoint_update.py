"""Refuse altered checkpoint overlays before any native compiler is invoked.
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
    accepted=load(root,recipe,manifest);assert accepted['data']['version']==4 and len(accepted['payloads'])==34
    protected={str(f):sha(f) for f in (root/'recipe.json',manifest,Path(__file__))}
    before=inventory(manifest.parent);out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);results=[]
    for kind in ('manifest','patch','base-manifest','base-payload','escape','rehashed-patch'):
        copy=out/kind;shutil.copytree(manifest.parent,copy);file=copy/'owned-update.json'
        data=json.loads(file.read_text(encoding='utf-8'));first=next(iter(data['updates'].values()))
        if kind=='manifest':
            data['referenceProviderSha256']='0'*64;save(file,data)
        elif kind=='patch':
            patch=copy/first['payload'];patch.write_bytes(patch.read_bytes()+b' ')
        elif kind=='base-manifest':
            base=copy/data['baseUpdate'];base.write_bytes(base.read_bytes()+b' ')
        elif kind=='base-payload':
            base=copy/data['baseUpdate'];inherited=json.loads(base.read_text(encoding='utf-8'))
            selected=next(row for key,row in inherited['updates'].items() if key.endswith('arm_slice.c'))
            payload=base.parent/selected['payload'];payload.write_bytes(payload.read_bytes()+b'\n/* changed */\n')
        elif kind=='escape':
            first['payload']='../outside.json';save(file,data)
        else:
            patch=copy/first['payload'];save(patch,{'edits':[[0,0,'/* extra code */\n']]})
            first['payloadSha256']=sha(patch);first['afterSha256']=hashlib.sha256(b'changed').hexdigest();save(file,data)
        refused=False
        try:load(root,recipe,file)
        except AssertionError as error:
            refused=True;reason=str(error) or 'integrity assertion'
        assert refused,kind
        results.append(dict(case=kind,rejected=True,reason=reason))
    assert inventory(manifest.parent)==before and len(load(root,recipe,manifest)['payloads'])==34
    for file,digest in protected.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=protected,cases=results,negativeControls=6,compilerInvoked=False,
        acceptedProfileUnchanged=True,closedProfile=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=6,compilerInvoked=False)))


if __name__=='__main__':main()
