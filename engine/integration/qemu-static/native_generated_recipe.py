"""Remove generated metadata inputs from the frozen ARM replay packet.
Historical hashes/signatures remain explicit regression oracles, not payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
from native_packet_sdk import packet,sha,save
from native_configuration_graph import compiler_records,fingerprint


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('packet','evidence','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    original = a.packet.resolve()
    parent = packet(original)
    assert parent['version']==7
    names = ('compile_commands.json','build.ninja','block.syms','qemu.syms')
    excluded = {'fs/native/out-module/'+name for name in names}
    assert {n for n in parent['files'] if n.startswith('fs/native/out-module/')}==excluded
    for name in ('block.syms','qemu.syms'):
        assert (original/'fs/native/out-module'/name).read_bytes()==b'','cannot remove a nonempty symbol response'
    rows = json.loads((original/'fs/native/out-module/compile_commands.json').read_text())
    records = compiler_records(rows,Path('.'),Path('.'),Path('.'),False)
    assert len(records)==2090
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    for path in original.rglob('*'):
        relative = path.relative_to(original)
        if '__pycache__' in relative.parts or relative.as_posix() in excluded:
            continue
        if path.is_file():
            dest = out/relative
            dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy2(path,dest)
    shutil.copy2(original/'recipe.json',out/'metadata-parent-recipe.json')
    shutil.copy2(a.evidence,out/'metadata-evidence.zip')
    directory = Path(__file__).resolve().parent
    for name in ('native_packet_sdk.py','native_generators.py','native_configured_recipe.py','native_configuration_driver.py',
        'probe_native_configuration.py','native_configuration_graph.py'):
        shutil.copy2(directory/name,out/('replay.py' if name=='native_packet_sdk.py' else name))
    recipe = copy.deepcopy(parent)
    recipe['version']=8
    recipe['files']={name:row for name,row in parent['files'].items() if name not in excluded}
    recipe['link']=[value for value in parent['link'] if value not in ('@block.syms','@qemu.syms')]
    assert len(recipe['link'])==len(parent['link'])-2
    recipe['metadata'] = dict(parentRecipeSha256=sha(out/'metadata-parent-recipe.json'),removed={name:parent['files'][name] for name in excluded},
        compilerSignature=dict(schema=1,entries=2090,normalizedSha256=fingerprint(records),
            sourceTemplateSha256=parent['files']['fs/native/out-module/compile_commands.json']['templateSha256']),
        generatorCommandsSignature=fingerprint(json.loads((original/'generator-plan.json').read_text())['commands']))
    recipe['generation']['moduleSha256']=sha(out/'native_generators.py')
    recipe['replaySha256']=sha(out/'replay.py')
    recipe['configuration']['tools']={name:sha(out/name) for name in parent['configuration']['tools']}
    recipe['scope']='Frozen 722-unit ARM profile with source configuration and fresh metadata verification; no out-module snapshot inputs. Source/SDK provisioning, notices, CI, variants and full audit remain open.'
    save(out/'recipe.json',recipe)
    (out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n')
    packet(out)
    save(out/'metadata-preparation.json',dict(passed=True,parentPacket=str(original),parentRecipeSha256=sha(original/'recipe.json'),
        recipeSha256=sha(out/'recipe.json'),metadataInputsRemoved=4,remainingTemplates=len(recipe['files']),
        compilerSignature=recipe['metadata']['compilerSignature'],emptyResponseArgumentsRemoved=2,
        rawMetadataBodiesRetained=False,nativeBuildPerformed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,version=8,remainingTemplates=len(recipe['files']),outModuleSnapshotInputs=0)),flush=True)


if __name__=='__main__':
    main()
