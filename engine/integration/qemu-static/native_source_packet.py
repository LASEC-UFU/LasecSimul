"""Supply v8 compilation templates from a pinned source package.
The seed deliberately excludes all fs/native/src-module payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
from native_packet_sdk import packet,sha,save,child
from native_source_provider import inventory,restore
from native_configured_recipe import validate as configured_inputs

PREFIX='fs/native/src-module/'


def files(root):
    return {p.relative_to(root).as_posix():sha(p) for p in root.rglob('*')
        if p.is_file() and '__pycache__' not in p.relative_to(root).parts and p.suffix!='.pyc'}


def copy_file(source,destination):
    destination.parent.mkdir(parents=True,exist_ok=True)
    shutil.copy2(source,destination)


def slim(args):
    original=args.packet.resolve()
    recipe=packet(original)
    assert recipe['version']==8
    source_rows={n:r for n,r in recipe['files'].items() if n.startswith(PREFIX)}
    assert len(source_rows)==1515
    before=files(original)
    assert 'source-seed.json' not in before
    output=args.output.resolve()
    output.mkdir(parents=True,exist_ok=False)
    selected={n:h for n,h in before.items() if not n.startswith(PREFIX)}
    for name,digest in selected.items():
        copy_file(child(original,name),child(output,name))
        assert sha(child(output,name))==digest,name
    assert files(original)==before,'original packet changed'
    assert files(output)==selected
    save(output/'source-seed.json',dict(schema=1,passed=True,nativeRecipeSha256=sha(output/'recipe.json'),
        files=selected,sourceRowsExcluded=source_rows,excludedPayloads=len(before)-len(selected),
        sourceProviderToolSha256=sha(Path(__file__)),nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,excludedSourceTemplates=len(source_rows),seedFiles=len(selected))),flush=True)


def hydrate(args):
    seed=args.packet.resolve()
    spec=json.loads((seed/'source-seed.json').read_text())
    assert spec['schema']==1 and spec['passed']
    assert spec['sourceProviderToolSha256']==sha(Path(__file__)),'source packet tool changed'
    assert files(seed)=={**spec['files'],'source-seed.json':sha(seed/'source-seed.json')},'seed file inventory changed'
    assert not any(n.startswith(PREFIX) for n in spec['files']),'seed retains source payloads'
    assert not (seed/PREFIX).exists(),'seed source directory must be absent'
    recipe=json.loads((seed/'recipe.json').read_text())
    assert recipe['version']==8
    assert sha(seed/'recipe.json')==spec['nativeRecipeSha256']==(seed/'recipe.sha256').read_text().strip()
    rows={n:r for n,r in recipe['files'].items() if n.startswith(PREFIX)}
    assert rows==spec['sourceRowsExcluded'] and len(rows)==1515
    expected=configured_inputs(seed,recipe)['inventory']
    package=args.source_package.resolve()
    descriptor=package/'source-recipe.json'
    assert sha(descriptor)==(package/'source-recipe.sha256').read_text().strip()
    source_recipe=json.loads(descriptor.read_text())
    assert source_recipe['nativeRecipeSha256']==spec['nativeRecipeSha256'],'source package recipe mismatch'
    assert source_recipe['expectedFiles']==expected,'source package inventory mismatch'
    for name,row in rows.items():
        assert expected[name.removeprefix(PREFIX)]==row['templateSha256'],('source bytes require an unapproved transformation',name)
    output=args.output.resolve()
    assert not output.exists(),'hydrated packet destination already exists'
    restore(argparse.Namespace(package=package,output=args.source_output))
    source=args.source_output.resolve()
    assert inventory(source)==expected
    output.mkdir(parents=True)
    for name,digest in spec['files'].items():
        copy_file(child(seed,name),child(output,name))
        assert sha(child(output,name))==digest
    for name,row in rows.items():
        copy_file(child(source,name.removeprefix(PREFIX)),child(output,name))
        assert sha(child(output,name))==row['templateSha256'],name
    packet(output)
    assert sha(output/'recipe.json')==spec['nativeRecipeSha256']
    assert files(seed)=={**spec['files'],'source-seed.json':sha(seed/'source-seed.json')}
    save(output/'source-hydration.json',dict(passed=True,nativeRecipeSha256=spec['nativeRecipeSha256'],
        sourceRecipeSha256=sha(descriptor),seedDescriptorSha256=sha(seed/'source-seed.json'),
        sourceProviderToolSha256=sha(Path(__file__)),restorationReportSha256=sha(source.with_name(source.name+'-restoration.json')),
        reconstructedCompilationTemplates=len(rows),sourceFiles=len(expected),oldSourcePayloadsPresent=False,
        sourceTemplateTransformations=0,recipeChanged=False,originalPacketRead=False,
        nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,reconstructedCompilationTemplates=len(rows),recipeChanged=False)),flush=True)


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    commands=parser.add_subparsers(dest='mode',required=True)
    for mode in ('slim','hydrate'):
        command=commands.add_parser(mode)
        for name in ('packet','output'):
            command.add_argument('--'+name,type=Path,required=True)
        if mode=='hydrate':
            for name in ('source-package','source-output'):
                command.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    slim(args) if args.mode=='slim' else hydrate(args)


if __name__=='__main__':main()
