"""Reject corrupt source seeds and incompatible source packages before restore.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
from native_packet_sdk import sha,save


def main():
    assert __debug__
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('packet','source-package','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    root=a.output.resolve()
    root.mkdir(parents=True,exist_ok=False)
    tool=Path(__file__).with_name('native_source_packet.py')
    inputs={str(path.resolve()):sha(path) for path in (tool,Path(__file__),a.packet/'source-seed.json',a.source_package/'source-recipe.json')}
    cases=('seed-file','unexpected-file','source-directory','tool-binding','source-descriptor',
        'recipe-binding','source-inventory','existing-output','optimized-python')
    rows=[]
    for label in cases:
        case=root/label
        seed=case/'seed'
        shutil.copytree(a.packet,seed)
        package=case/'package'
        package.mkdir()
        for name in ('source-recipe.json','source-recipe.sha256'):
            shutil.copy2(a.source_package/name,package/name)
        if label=='seed-file':
            with (seed/'recipe.sha256').open('ab') as stream:stream.write(b'corrupt')
        elif label=='unexpected-file':(seed/'unexpected').write_bytes(b'extra')
        elif label=='source-directory':(seed/'fs/native/src-module').mkdir(parents=True)
        elif label=='tool-binding':
            model=json.loads((seed/'source-seed.json').read_text())
            model['sourceProviderToolSha256']='0'*64
            save(seed/'source-seed.json',model)
        elif label=='source-descriptor':
            with (package/'source-recipe.json').open('ab') as stream:stream.write(b' ')
        elif label in ('recipe-binding','source-inventory'):
            model=json.loads((package/'source-recipe.json').read_text())
            if label=='recipe-binding':model['nativeRecipeSha256']='0'*64
            else:model['expectedFiles'].pop(next(iter(model['expectedFiles'])))
            save(package/'source-recipe.json',model)
            (package/'source-recipe.sha256').write_text(sha(package/'source-recipe.json')+'\n')
        output=case/'hydrated'
        source=case/'source'
        if label=='existing-output':
            output.mkdir()
            (output/'sentinel').write_bytes(b'keep')
        command=[sys.executable,'-B']+(['-O'] if label=='optimized-python' else [])
        command += [str(tool),'hydrate','--packet',str(seed),'--source-package',str(package),
            '--source-output',str(source),'--output',str(output)]
        done=subprocess.run(command,capture_output=True)
        (case/'result.log').write_bytes(done.stdout+done.stderr)
        assert done.returncode!=0 and not source.exists(),label
        expected={'seed-file':'seed file inventory changed','unexpected-file':'seed file inventory changed',
            'source-directory':'seed source directory must be absent','tool-binding':'source packet tool changed',
            'source-descriptor':None,'recipe-binding':'source package recipe mismatch',
            'source-inventory':'source package inventory mismatch','existing-output':'hydrated packet destination already exists',
            'optimized-python':'verification requires Python without -O'}[label]
        if expected:assert expected.encode() in done.stderr,label
        if label=='existing-output':assert (output/'sentinel').read_bytes()==b'keep'
        else:assert not output.exists(),label
        rows.append(dict(case=label,passed=True,returncode=done.returncode,sourceOutputCreated=False,
            payloadsCopied=False,logSha256=sha(case/'result.log')))
    for path,digest in inputs.items():assert sha(path)==digest,path
    save(root/'report.json',dict(passed=True,cases=rows,inputs=inputs,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=len(rows))))


if __name__=='__main__':main()
