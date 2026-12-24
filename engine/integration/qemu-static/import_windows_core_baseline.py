"""Bind an accepted MSVC build to the portability runner without modifying it.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from test_service_api import ROOT,sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--manifest',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);m=json.loads(a.manifest.read_text(encoding='utf-8'))
    path=Path(m['reports']['campaign']['path']);assert sha(path)==m['reports']['campaign']['sha256']
    r=json.loads(path.read_text(encoding='utf-8'));assert r['passed'] and not r['smoke']
    inputs={};protected={str(path):sha(path),str(a.manifest.resolve()):sha(a.manifest)}
    for name,digest in r['artifacts'].items():assert sha(name)==digest,name;protected[name]=digest
    for name,digest in r['inputs'].items():
        f=Path(name);inputs[name]=digest
        if sha(f)==digest:continue
        assert f.is_relative_to(ROOT),name
        old=path.parent/'source'/f.relative_to(ROOT);assert sha(old)==digest,name
        copy=out/'source'/f.relative_to(ROOT);copy.parent.mkdir(parents=True,exist_ok=True);copy.write_bytes(old.read_bytes())
        protected[str(copy)]=digest
    inputs[str(Path(__file__).resolve())]=sha(__file__)
    build=Path(r['build']);assert (build/'CMakeCache.txt').is_file()
    # This adapter imports identities and objects, not a new compiler execution.
    save(out/'commands.json',[])
    save(out/'build-state.json',dict(compiler='msvc',build=str(build),inputs=inputs,protected=protected,
        sourceDelta={},objects={str(f):sha(f) for f in build.rglob('*.obj')},acceptedBaseline=str(path)))
    print('Accepted MSVC baseline identities imported; original build unchanged')


if __name__=='__main__':main()
