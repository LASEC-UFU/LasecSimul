# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise reviewed own-source profile validation before native compilation."""
import argparse
import copy
import json
from pathlib import Path
import shutil
from native_owned_update import load,NAMES,WORK_NAME,ADMISSION_FILES
from native_packet_sdk import packet,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','update','output'):p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args();root=args.packet.resolve();recipe=packet(root);original=args.update.resolve();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    accepted=load(root,recipe,original);names=set(accepted['payloads']);assert names in (set(NAMES),set(NAMES)|{WORK_NAME},set(NAMES)|{WORK_NAME}|set(ADMISSION_FILES))
    controls=[];first=next(name for name in NAMES if name.endswith('/arm_runtime.c'))
    cases=('version','kind','parent','missing','extra','before','after','escape','extra-code','wrong-budget')
    if WORK_NAME in names:cases+=('work-skip','work-reference','work-guard')
    if set(ADMISSION_FILES)<=names:cases+=('admission-source','admission-before','admission-reference','admission-missing','admission-export','admission-provider','admission-escape','admission-report')
    for name in cases:
        directory=out/name;shutil.copytree(original.parent,directory);manifest=directory/original.name;data=json.loads(manifest.read_text())
        if name=='version':data['version']+=1
        elif name=='kind':data['kind']='arbitrary-source-update'
        elif name=='parent':data['baseRecipeSha256']='0'*64
        elif name=='missing':del data['updates'][first]
        elif name=='extra':data['updates']['fs/project/unreviewed.c']=copy.deepcopy(data['updates'][first])
        elif name=='before':data['updates'][first]['beforeSha256']='0'*64
        elif name=='after':data['updates'][first]['afterSha256']='0'*64
        elif name=='escape':data['updates'][first]['payload']='../outside.c'
        elif name.startswith('admission-'):
            header='fs/project/engine/cpu/include/lqemu/cpu_io_admission.h';row=data['updates'][header]
            if name=='admission-source':
                file=directory/row['payload'];file.write_bytes(file.read_bytes()+b'\n/* unreviewed */\n');row['afterSha256']=sha(file)
            elif name=='admission-before':row['beforeSha256']='0'*64
            elif name=='admission-reference':row['referencePayload']=row['payload'];row['referenceSha256']=row['afterSha256']
            elif name=='admission-missing':del data['updates'][header]
            elif name=='admission-export':
                row=data['updates']['fs/native/arm-frequency-library/checked-arm.def'];file=directory/row['payload'];raw=file.read_bytes();assert b' @1\n' in raw
                file.write_bytes(raw.replace(b' @1\n',b' @2\n',1));row['afterSha256']=sha(file)
            elif name=='admission-provider':data['admissionReferenceProviderSha256']='0'*64
            elif name=='admission-escape':row['payload']='../outside.h'
            else:data['admissionReferenceNativeReportSha256']='g'*64
        elif name.startswith('work-'):
            row=data['updates'][WORK_NAME]
            file=directory/row['referencePayload' if name=='work-reference' else 'payload'];raw=file.read_bytes()
            if name=='work-reference':file.write_bytes(raw+b'\n/* unreviewed reference */\n');row['referenceSha256']=sha(file)
            else:
                before,after=(b'process_queued_cpu_work(cpu);',b'/* work dropped */') if name=='work-skip' else (b'if (!cpu_work_list_empty(cpu))',b'if (false)')
                assert raw.count(before)==1;file.write_bytes(raw.replace(before,after));row['afterSha256']=sha(file)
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
