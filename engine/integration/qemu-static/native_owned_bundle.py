# SPDX-License-Identifier: GPL-3.0-or-later
"""Package and replay a v8 native packet with its reviewed own-source profile."""
import argparse
import hashlib
import importlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def save(file,data):Path(file).write_text(json.dumps(data,indent=2)+'\n',encoding='utf-8',newline='\n')
def inventory(root):return {file.relative_to(root).as_posix():sha(file) for file in root.rglob('*') if file.is_file()}


def pack(args):
    from native_packet_sdk import packet,child
    from native_owned_update import load
    root=args.packet.resolve();profile=args.update.resolve();recipe=packet(root);owned=load(root,recipe,profile)
    output=args.output.resolve();assert not output.is_relative_to(root) and not output.is_relative_to(profile.parent)
    receipt=output.with_name(output.name+'-preparation.json');assert not receipt.exists()
    before=inventory(root);output.mkdir(parents=True,exist_ok=False)
    shutil.copytree(root,output/'packet',copy_function=shutil.copy2)
    update=output/'update';update.mkdir();shutil.copy2(profile,update/'owned-update.json')
    if owned['data']['version'] in (4,5,6,7,8,9,10):
        for name in owned['inputs']:
            file=Path(name)
            if file==profile or not file.is_relative_to(profile.parent):continue
            target=child(update,file.relative_to(profile.parent));target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy2(file,target)
    else:
        for row in owned['data']['updates'].values():
            for key in ('referencePayload','payload'):
                if row[key] is None:continue # reviewed addition has no old source
                target=child(update,row[key]);target.parent.mkdir(parents=True,exist_ok=True)
                shutil.copy2(child(profile.parent,row[key]),target)
    tools=output/'tools';tools.mkdir()
    names=['native_packet_sdk.py','native_owned_update.py']
    if owned['data']['version'] in (4,5,6,7,8,9,10):names.append('native_checkpoint_update.py')
    if owned['data']['version'] in (5,6,7,8,9,10):names.append('native_single_capture_update.py')
    if owned['data']['version'] in (6,7,8,9,10):names.append('native_nvic_snapshot_update.py')
    if owned['data']['version'] in (7,8,9,10):names.append('native_cpu_numeric_update.py')
    if owned['data']['version'] in (8,9,10):names.append('native_unit_tb_update.py')
    if owned['data']['version'] in (9,10):names.append('native_snapshot_view_update.py')
    if owned['data']['version']==10:names.append('native_direct_checkpoint_update.py')
    for name in names:shutil.copy2(Path(__file__).with_name(name),tools/name)
    shutil.copy2(__file__,output/'rebuild.py')
    descriptor=dict(schema=1,kind='reviewed-own-native-bundle',baseRecipeSha256=sha(root/'recipe.json'),
        ownedUpdateSha256=sha(profile),files=inventory(output),sdkIncluded=False,configurationSourcesIncluded=False)
    save(output/'bundle.json',descriptor);(output/'bundle.sha256').write_text(sha(output/'bundle.json')+'\n',encoding='ascii')
    assert inventory(root)==before
    save(receipt,dict(passed=True,inputs={str(root/'recipe.json'):sha(root/'recipe.json'),str(profile):sha(profile),str(Path(__file__).resolve()):sha(__file__)},
        bundleManifestSha256=sha(output/'bundle.json'),files=len(descriptor['files']),ownedSourceUpdates=len(owned['payloads']),
        basePacketChanged=False,compilerInvoked=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,bundleManifestSha256=sha(output/'bundle.json'),files=len(descriptor['files']))),flush=True)


def validate(root):
    descriptor=root/'bundle.json';data=json.loads(descriptor.read_text(encoding='utf-8'))
    assert set(data)=={'schema','kind','baseRecipeSha256','ownedUpdateSha256','files','sdkIncluded','configurationSourcesIncluded'}
    assert data['schema']==1 and data['kind']=='reviewed-own-native-bundle'
    assert sha(descriptor)==(root/'bundle.sha256').read_text().strip()
    assert inventory(root)=={**data['files'],'bundle.json':sha(descriptor),'bundle.sha256':sha(root/'bundle.sha256')},'bundle inventory changed'
    assert not data['sdkIncluded'] and not data['configurationSourcesIncluded']
    assert sha(root/'packet/recipe.json')==data['baseRecipeSha256'] and sha(root/'update/owned-update.json')==data['ownedUpdateSha256']
    sys.path.insert(0,str(root/'tools'))
    sdk=importlib.import_module('native_packet_sdk');updates=importlib.import_module('native_owned_update')
    assert Path(sdk.__file__).resolve()==root/'tools/native_packet_sdk.py'
    assert Path(updates.__file__).resolve()==root/'tools/native_owned_update.py'
    owned=updates.load(root/'packet',sdk.packet(root/'packet'),root/'update/owned-update.json')
    if owned['data']['version'] in (4,5,6,7,8,9,10):
        module=importlib.import_module('native_checkpoint_update')
        assert Path(module.__file__).resolve()==root/'tools/native_checkpoint_update.py'
    if owned['data']['version'] in (5,6,7,8,9,10):
        module=importlib.import_module('native_single_capture_update')
        assert Path(module.__file__).resolve()==root/'tools/native_single_capture_update.py'
    if owned['data']['version'] in (6,7,8,9,10):
        module=importlib.import_module('native_nvic_snapshot_update')
        assert Path(module.__file__).resolve()==root/'tools/native_nvic_snapshot_update.py'
    if owned['data']['version'] in (7,8,9,10):
        module=importlib.import_module('native_cpu_numeric_update')
        assert Path(module.__file__).resolve()==root/'tools/native_cpu_numeric_update.py'
    if owned['data']['version'] in (8,9,10):
        module=importlib.import_module('native_unit_tb_update')
        assert Path(module.__file__).resolve()==root/'tools/native_unit_tb_update.py'
    if owned['data']['version'] in (9,10):
        module=importlib.import_module('native_snapshot_view_update')
        assert Path(module.__file__).resolve()==root/'tools/native_snapshot_view_update.py'
    if owned['data']['version']==10:
        module=importlib.import_module('native_direct_checkpoint_update')
        assert Path(module.__file__).resolve()==root/'tools/native_direct_checkpoint_update.py'
    return data,owned


def replay(args):
    root=args.bundle.resolve();data,owned=validate(root)
    if args.mode=='verify':
        print(json.dumps(dict(passed=True,bundleManifestSha256=sha(root/'bundle.json'),ownedSourceUpdates=len(owned['payloads']))),flush=True)
        return
    output=args.output.resolve();work=args.configuration_work_root.resolve()
    assert not output.exists() and not output.is_relative_to(root) and not work.is_relative_to(root)
    receipt=output.with_name(output.name+'-bundle-execution.json');assert not receipt.exists()
    command=[sys.executable,'-B',str(root/'tools/native_packet_sdk.py'),args.mode,'--packet',str(root/'packet'),
        '--owned-update',str(root/'update/owned-update.json'),'--sdk-root',str(args.sdk_root.resolve()),'--output',str(output),'--jobs',str(args.jobs),
        '--generator-python',str(args.generator_python.resolve()),'--configuration-source-root',str(args.configuration_source_root.resolve()),
        '--configuration-sdk-root',str(args.configuration_sdk_root.resolve()),'--configuration-python',str(args.configuration_python.resolve()),
        '--configuration-work-root',str(work)]
    env=dict(os.environ);env.pop('PYTHONPATH',None);env.pop('PYTHONHOME',None)
    # -B on the launcher does not cover Python processes started by configure.
    # Keep the archive SDK's declared file inventory immutable in descendants.
    env['PYTHONDONTWRITEBYTECODE']='1'
    before=sha(root/'bundle.json');result=subprocess.run(command,cwd=root.parent,env=env)
    assert inventory(root)=={**data['files'],'bundle.json':sha(root/'bundle.json'),'bundle.sha256':sha(root/'bundle.sha256')}
    output.parent.mkdir(parents=True,exist_ok=True)
    save(receipt,dict(passed=result.returncode==0,bundleManifestSha256=before,command=command,cwd=str(root.parent),returncode=result.returncode,
        ownedSourceUpdates=len(owned['payloads']),bundleChanged=False,pythonPathRemoved=True,pythonBytecodeDisabled=True,
        reportSha256=sha(output/'report.json') if (output/'report.json').exists() else None,fullAuditComplete=False))
    raise SystemExit(result.returncode)


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    sys.dont_write_bytecode=True
    p=argparse.ArgumentParser(description=__doc__);commands=p.add_subparsers(dest='mode',required=True)
    prepare=commands.add_parser('pack')
    for name in ('packet','update','output'):prepare.add_argument('--'+name,type=Path,required=True)
    for mode in ('verify','build','generate'):
        command=commands.add_parser(mode);command.add_argument('--bundle',type=Path,default=Path(__file__).resolve().parent)
        if mode!='verify':
            for name in ('sdk-root','output','generator-python','configuration-source-root','configuration-sdk-root','configuration-python','configuration-work-root'):
                command.add_argument('--'+name,type=Path,required=True)
            command.add_argument('--jobs',type=int,default=2)
    args=p.parse_args()
    if args.mode in ('build','generate') and not 1<=args.jobs<=2:raise SystemExit('jobs must be between 1 and 2')
    pack(args) if args.mode=='pack' else replay(args)


if __name__=='__main__':main()
