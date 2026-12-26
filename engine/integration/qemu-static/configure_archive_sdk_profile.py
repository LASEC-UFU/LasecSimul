"""Bind the reviewed archive-only configuration runtime to an ARM v8 bundle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
import subprocess
import sys
from native_owned_bundle import inventory, sha, save, validate
from native_configured_recipe import ARCHIVE_RUNTIME_PROFILE, ARCHIVE_SDK_DESCRIPTOR, archive_runtime_profile


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('bundle','sdk-descriptor','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    root,descriptor,out=a.bundle.resolve(),a.sdk_descriptor.resolve(),a.output.resolve()
    assert sha(descriptor)==ARCHIVE_SDK_DESCRIPTOR,'unreviewed archive SDK descriptor'
    before=inventory(root)
    data,owned=validate(root)
    assert len(owned['payloads'])==14 and owned['data']['version']==3
    recipe=json.loads((root/'packet/recipe.json').read_text(encoding='utf-8'))
    assert recipe['version']==8 and 'runtimeProfile' not in recipe['configuration']
    assert not out.exists() and not out.is_relative_to(root)
    shutil.copytree(root,out,copy_function=shutil.copy2)
    module=Path(__file__).with_name('native_configured_recipe.py')
    shutil.copy2(module,out/'packet/native_configured_recipe.py')
    shutil.copy2(descriptor,out/'packet/configuration-sdk.json')
    recipe['configuration']['tools']['native_configured_recipe.py']=sha(module)
    recipe['configuration']['runtimeProfile']=dict(ARCHIVE_RUNTIME_PROFILE)
    archive_runtime_profile(out/'packet',recipe)
    save(out/'packet/recipe.json',recipe)
    (out/'packet/recipe.sha256').write_text(sha(out/'packet/recipe.json')+'\n',encoding='ascii')
    update=copy.deepcopy(owned['data'])
    update['baseRecipeSha256']=sha(out/'packet/recipe.json')
    save(out/'update/owned-update.json',update)
    result=dict(data)
    result['baseRecipeSha256']=sha(out/'packet/recipe.json')
    result['ownedUpdateSha256']=sha(out/'update/owned-update.json')
    files=inventory(out)
    result['files']={n:h for n,h in files.items() if n not in ('bundle.json','bundle.sha256')}
    save(out/'bundle.json',result)
    (out/'bundle.sha256').write_text(sha(out/'bundle.json')+'\n',encoding='ascii')
    command=[sys.executable,'-B',str(out/'rebuild.py'),'verify']
    check=subprocess.run(command,cwd=out.parent,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
    assert not check.returncode,check.stdout.decode(errors='replace')[-4000:]
    assert inventory(root)==before,'accepted parent bundle changed'
    save(out.with_name(out.name+'-preparation.json'),dict(passed=True,
        inputs={str(root/'bundle.json'):sha(root/'bundle.json'),str(descriptor):sha(descriptor),str(module):sha(module),str(Path(__file__).resolve()):sha(__file__)},
        parentBundleManifestSha256=sha(root/'bundle.json'),bundleManifestSha256=sha(out/'bundle.json'),files=len(result['files']),
        archiveSdkDescriptorSha256=sha(descriptor),nativePayloadsChanged=False,nativePayloads=14,
        configurationRuntimeProfile=ARCHIVE_RUNTIME_PROFILE,parentBundleChanged=False,
        verification=dict(command=command,returncode=check.returncode,stdout=check.stdout.decode(errors='replace')),
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True,files=len(result['files']),bundleManifestSha256=sha(out/'bundle.json'))))


if __name__=='__main__':
    main()
