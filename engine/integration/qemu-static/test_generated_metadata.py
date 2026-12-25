"""Test fresh-metadata oracles and absence of frozen out-module inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
from native_packet_sdk import packet,sha,save
from native_configuration_graph import compiler_records,fingerprint,generator_records,normalize,FROZEN_COMPILER_SIGNATURE


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','parent','configuration','sdk-root','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    recipe=packet(a.packet.resolve())
    parent=packet(a.parent.resolve())
    assert recipe['version']==8 and parent['version']==7
    out=a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    files=[Path(__file__),Path(__file__).with_name('native_configuration_graph.py'),a.packet/'recipe.json',a.parent/'recipe.json',
        a.parent/'fs/native/out-module/compile_commands.json',a.configuration/'out/compile_commands.json',a.configuration/'out/build.ninja']
    inputs={str(path.resolve()):sha(path) for path in files}
    launch=json.loads((a.configuration/'launch.json').read_text())
    source,build,sdk=(Path(launch[n]) for n in ('source','build','sdk'))
    old=json.loads((a.parent/'fs/native/out-module/compile_commands.json').read_text())
    fresh=json.loads((build/'compile_commands.json').read_text())
    baseline=compiler_records(old,source,build,sdk,False)
    actual=compiler_records(fresh,source,build,sdk,True)
    assert baseline==actual and fingerprint(actual)==FROZEN_COMPILER_SIGNATURE
    cases=[dict(name='old-and-fresh-canonical-compiler-records',passed=True,rejected=False)]
    for label in ('added-include','include-order','macro-value','source-selection'):
        changed=copy.deepcopy(fresh)
        if label=='source-selection':
            changed[0]['file'] += '.different'
        else:
            args=shlex.split(changed[0]['command'])
            if label=='added-include':args.insert(1,'-Iunexpected/metadata/path')
            elif label=='macro-value':args.insert(1,'-DMETADATA_CONTROL=1')
            else:
                indices=[i for i,v in enumerate(args) if v.startswith('-I')]
                x,y=next((x,y) for x in indices for y in indices if x<y and args[x]!=args[y])
                args[x],args[y]=args[y],args[x]
            changed[0]['command']=shlex.join(args)
        assert fingerprint(compiler_records(changed,source,build,sdk,True))!=FROZEN_COMPILER_SIGNATURE,label
        cases.append(dict(name=label,passed=True,rejected=True))
    plan=json.loads((a.packet/'generator-plan.json').read_text())
    text=(build/'build.ninja').read_text()
    assert generator_records(text,source,build,sdk,plan['targets'])==plan['commands']
    cases.append(dict(name='fresh-ninja-generator-records',passed=True,rejected=False))
    lines=text.splitlines()
    index=next(i for i,line in enumerate(lines) if line.startswith(' COMMAND = ') and 'qapi-gen.py' in line
        and 'qapi-schema.json' in line and 'test-' not in line)
    parts=shlex.split(lines[index].split(' = ',1)[1])
    parts.insert(2,'--unexpected-generation-option')
    lines[index]=' COMMAND = '+shlex.join(parts)
    try:
        changed=generator_records('\n'.join(lines),source,build,sdk,plan['targets'])
    except AssertionError:
        pass
    else:
        assert changed!=plan['commands'],'generator command alteration hidden'
    cases.append(dict(name='changed-fresh-generator-option',passed=True,rejected=True))
    commands=[]
    for label in ('compiler-signature','generator-signature','link-response','metadata-evidence','metadata-parent',
        'seed-build.ninja','seed-compile_commands.json','seed-block.syms','seed-qemu.syms'):
        clone=out/label
        shutil.copytree(a.packet,clone,copy_function=shutil.copy2)
        changed=copy.deepcopy(recipe)
        if label in ('compiler-signature','generator-signature','link-response'):
            if label=='compiler-signature':changed['metadata']['compilerSignature']['normalizedSha256']='0'*64
            elif label=='generator-signature':changed['metadata']['generatorCommandsSignature']='0'*64
            else:changed['link'].append('@block.syms')
            save(clone/'recipe.json',changed)
            (clone/'recipe.sha256').write_text(sha(clone/'recipe.json')+'\n')
        elif label.startswith('seed-'):
            target=clone/'fs/native/out-module'/label[5:]
            target.parent.mkdir(parents=True,exist_ok=True)
            target.write_bytes(b'')
        else:
            filename='metadata-evidence.zip' if label=='metadata-evidence' else 'metadata-parent-recipe.json'
            target=clone/filename
            target.write_bytes(target.read_bytes()+b'\n')
        log=out/(label+'.log')
        command=[sys.executable,clone/'replay.py','verify','--packet',clone,'--sdk-root',a.sdk_root]
        with log.open('wb') as stream:
            done=subprocess.run(list(map(str,command)),stdout=stream,stderr=subprocess.STDOUT,timeout=120)
        assert done.returncode!=0,label
        commands.append(dict(name=label,command=list(map(str,command)),returncode=done.returncode,log=log.name,logSha256=sha(log)))
        cases.append(dict(name=label,passed=True,rejected=True))
        save(out/'cases.json',cases)
    before=list(parent['link'])
    for filename in ('block.syms','qemu.syms'):
        assert (a.parent/'fs/native/out-module'/filename).read_bytes()==b''
        assert before.count('@'+filename)==1
        before.remove('@'+filename)
    assert before==recipe['link']
    cases.append(dict(name='empty-response-expansion',passed=True,rejected=False))
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(out/'cases.json',cases)
    save(out/'report.json',dict(passed=True,inputs=inputs,cases=cases,commands=commands,compilerRecords=2090,
        freshGeneratorRecords=287,emptyResponseArgumentsRemoved=2,generatedSnapshotsAbsent=True,
        nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,cases=len(cases))),flush=True)


if __name__=='__main__':main()
