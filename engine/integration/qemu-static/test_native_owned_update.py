# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise reviewed own-source profile validation before native compilation."""
import argparse
import copy
import json
from pathlib import Path
import shutil
from native_owned_update import load,NAMES
from native_packet_sdk import packet,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','update','output'):p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args();root=args.packet.resolve();recipe=packet(root);original=args.update.resolve();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    accepted=load(root,recipe,original);assert len(accepted['payloads'])==4
    controls=[];first=next(name for name in NAMES if name.endswith('/arm_runtime.c'))
    cases=('version','kind','parent','missing','extra','before','after','escape','extra-code','wrong-budget')
    for name in cases:
        directory=out/name;shutil.copytree(original.parent,directory);manifest=directory/original.name;data=json.loads(manifest.read_text())
        if name=='version':data['version']=2
        elif name=='kind':data['kind']='arbitrary-source-update'
        elif name=='parent':data['baseRecipeSha256']='0'*64
        elif name=='missing':del data['updates'][first]
        elif name=='extra':data['updates']['fs/project/unreviewed.c']=copy.deepcopy(data['updates'][first])
        elif name=='before':data['updates'][first]['beforeSha256']='0'*64
        elif name=='after':data['updates'][first]['afterSha256']='0'*64
        elif name=='escape':data['updates'][first]['payload']='../outside.c'
        else:
            payload=directory/data['updates'][first]['payload'];raw=payload.read_bytes()
            payload.write_bytes(raw+b'\n/* extra source change */\n' if name=='extra-code' else raw.replace(b'tb-size=64',b'tb-size=128'))
            data['updates'][first]['afterSha256']=sha(payload)
        save(manifest,data)
        try:load(root,recipe,manifest)
        except (AssertionError,ValueError):controls.append(dict(name=name,rejected=True))
        else:raise AssertionError('accepted '+name)
    moved=out/'relocated update with spaces';shutil.copytree(original.parent,moved)
    replay=load(root,recipe,moved/original.name);assert replay['payloads']==accepted['payloads'] and replay['identity']==accepted['identity']
    save(out/'report.json',dict(passed=True,controls=controls,relocationEqual=True,baseRecipeSha256=sha(root/'recipe.json'),
        updateSha256=sha(original),validatorSha256=sha(Path(__file__).with_name('native_owned_update.py')),compilerInvoked=False))
    print(json.dumps(dict(passed=True,negativeControls=len(controls),relocationEqual=True)))


if __name__=='__main__':main()
