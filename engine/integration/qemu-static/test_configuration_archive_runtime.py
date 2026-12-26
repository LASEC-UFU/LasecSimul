"""Check the pinned SDK runtime and refuse altered profiles/inputs before build.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
import os
from pathlib import Path
import shutil
from native_configured_recipe import archive_runtime_profile, sha, save


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('bundle','sdk-root','legacy-python','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    packet=a.bundle.resolve()/'packet'
    sdk=a.sdk_root.resolve()
    out=a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    recipe=json.loads((packet/'recipe.json').read_text(encoding='utf-8'))
    python=sdk/'bin/python.exe'
    expected=archive_runtime_profile(packet,recipe,sdk,python)
    assert len(expected['files'])==17970
    checks=[]

    def refuse(name,action,diagnostic):
        try:
            action()
        except AssertionError as e:
            assert diagnostic in str(e),(name,str(e))
            checks.append(dict(name=name,rejected=True,diagnostic=str(e)))
        else:
            raise AssertionError('accepted '+name)

    for name,key,value in (('kind','kind','arbitrary'),('schema','schema',2),
        ('descriptor-path','descriptor','../configuration-sdk.json'),('descriptor-digest','descriptorSha256','0'*64)):
        bad=copy.deepcopy(recipe)
        bad['configuration']['runtimeProfile'][key]=value
        refuse(name,lambda bad=bad:archive_runtime_profile(packet,bad),'unreviewed configuration runtime profile')
    changed=out/'changed-packet'
    changed.mkdir()
    descriptor=packet/'configuration-sdk.json'
    (changed/'configuration-sdk.json').write_bytes(descriptor.read_bytes()+b'\n')
    refuse('descriptor-bytes',lambda:archive_runtime_profile(changed,recipe),'archive SDK descriptor fingerprint changed')
    refuse('wrong-layout',lambda:archive_runtime_profile(packet,recipe,sdk.parent/'usr',python),'requires its ucrt64 layout')
    refuse('legacy-venv',lambda:archive_runtime_profile(packet,recipe,sdk,a.legacy_python),'Python is outside archive SDK')
    empty=out/'empty-sdk/ucrt64'
    empty.mkdir(parents=True)
    refuse('missing-inputs',lambda:archive_runtime_profile(packet,recipe,empty,empty/'bin/python.exe'),'inventory changed')
    fork=out/'fork/msys64'
    def link(source,target):
        try:os.link(source,target)
        except OSError:shutil.copy2(source,target)
        return target
    shutil.copytree(sdk.parent,fork,copy_function=link)
    extra=fork/'unexpected-input.txt'
    extra.write_bytes(b'own fixture\n')
    refuse('extra-input',lambda:archive_runtime_profile(packet,recipe,fork/'ucrt64',fork/'ucrt64/bin/python.exe'),'inventory changed')
    assert extra.resolve().is_relative_to(out)
    extra.unlink()
    name=next(n for n in sorted(expected['files']) if n.endswith('/json/__init__.py'))
    target=fork/name
    replacement=target.with_name(target.name+'.mutation')
    replacement.write_bytes(target.read_bytes()+b'\n# own mutation fixture\n')
    assert replacement.resolve().is_relative_to(out) and target.resolve().is_relative_to(out)
    os.replace(replacement,target)  # replace the fork's link, preserve original
    refuse('stdlib-input',lambda:archive_runtime_profile(packet,recipe,fork/'ucrt64',fork/'ucrt64/bin/python.exe'),'inventory changed')
    assert archive_runtime_profile(packet,recipe,sdk,python)['files']==expected['files']
    legacy=copy.deepcopy(recipe)
    del legacy['configuration']['runtimeProfile']
    assert archive_runtime_profile(packet,legacy,sdk,a.legacy_python) is None
    save(out/'report.json',dict(passed=True,inputs={str(packet/'recipe.json'):sha(packet/'recipe.json'),
        str(descriptor):sha(descriptor),str(Path(__file__).resolve()):sha(__file__),
        str(Path(__file__).with_name('native_configured_recipe.py').resolve()):sha(Path(__file__).with_name('native_configured_recipe.py'))},
        negativeControls=checks,positiveArchiveRuntime=True,legacyProfilePreserved=True,
        sdkFilesVerified=17970,originalSdkUnchanged=True,compilerInvoked=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=len(checks),sdkFilesVerified=17970)))


if __name__=='__main__':
    main()
