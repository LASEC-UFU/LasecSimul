"""Fail-closed controls for the pinned direct-checkpoint source profile.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
from native_packet_sdk import packet,sha,save,child
from native_owned_update import load
from native_direct_checkpoint_update import PROFILE_SHA256,NAMES,ADDITIONS


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','profile','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.packet.resolve();profile=args.profile.resolve();recipe=packet(root)
    before={str(file):sha(file) for file in profile.parent.rglob('*') if file.is_file()}
    accepted=load(root,recipe,profile);assert sha(profile)==PROFILE_SHA256 and accepted['data']['version']==10 and len(accepted['payloads'])==47
    parent=profile.parent/'base/owned-update.json';old=load(root,recipe,parent);assert old['data']['version']==9 and len(old['payloads'])==40
    for name in NAMES:assert name in accepted['payloads']
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False);controls=[]
    def rejected(name,action,required=None):
        caught=None
        try:action()
        except (AssertionError,FileNotFoundError,ValueError) as error:caught=error
        assert caught is not None,name
        if required:assert required in str(caught),(name,str(caught))
        controls.append(dict(name=name,refused=True,errorType=type(caught).__name__,message=str(caught)))
    def copy_profile(name):
        target=out/name;shutil.copytree(profile.parent,target);return target/'owned-update.json'
    bad=copy_profile('unreviewed');data=json.loads(bad.read_text());data['version']=11;save(bad,data)
    rejected('unreviewed manifest',lambda:load(root,recipe,bad),'unreviewed direct checkpoint profile')
    bad=copy_profile('changed-payload');data=json.loads(bad.read_text());row=next(iter(data['updates'].values()));payload=child(bad.parent,row['payload']);payload.write_bytes(payload.read_bytes()+b' ')
    rejected('changed delta',lambda:load(root,recipe,bad))
    bad=copy_profile('changed-base');base=bad.parent/'base/owned-update.json';base.write_bytes(base.read_bytes()+b' ')
    rejected('changed inherited profile',lambda:load(root,recipe,bad))
    bad=copy_profile('missing-payload');data=json.loads(bad.read_text());payload=child(bad.parent,next(iter(data['updates'].values()))['payload']);payload.unlink()
    rejected('missing delta',lambda:load(root,recipe,bad))
    # A new file in a packet clone must not turn a declared addition into an
    # override. The original packet and approved profile remain untouched.
    shadow=out/'shadow-packet';shutil.copytree(root,shadow)
    addition=sorted(ADDITIONS)[0];file=child(shadow,addition);assert not file.exists();file.parent.mkdir(parents=True,exist_ok=True);file.write_bytes(b'/* unexpected pre-existing source */\n')
    rejected('addition shadows existing source',lambda:load(shadow,recipe,profile),'shadows an existing source')
    assert before=={str(file):sha(file) for file in profile.parent.rglob('*') if file.is_file()}
    assert sha(root/'recipe.json')==sha(shadow/'recipe.json')
    save(out/'report.json',dict(passed=True,inputs={str(file):sha(file) for file in (profile,root/'recipe.json',Path(__file__).resolve())},
        controls=controls,negativeControls=len(controls),sourceUpdates=47,legacySourceUpdates=40,
        acceptedProfileUnchanged=True,compilerInvoked=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=len(controls),sourceUpdates=47)))


if __name__=='__main__':main()
