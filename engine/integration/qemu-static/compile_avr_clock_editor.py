"""Compile the real extension tests into a fresh directory, refusing emit errors.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT, sha, save


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);extension=ROOT/'extension';node=Path(shutil.which('node'))
    compiler=extension/'node_modules/typescript/bin/tsc';config=out/'tsconfig.json'
    save(config,dict(extends=str(extension/'tsconfig.test.json'),compilerOptions=dict(outDir=str(out/'tests'),noEmitOnError=True)))
    files=[config,Path(__file__).resolve(),node,compiler,extension/'package.json',extension/'package-lock.json',extension/'tsconfig.test.json']
    files += [f for root in (extension/'src',extension/'test',extension/'node_modules/typescript/lib') for f in root.rglob('*') if f.is_file() and f.suffix in ('.ts','.js','.json')]
    inputs={str(f):sha(f) for f in files};cmd=[str(node),str(compiler),'-p',str(config)];log=out/'tsc.log'
    with log.open('wb') as stream:r=subprocess.run(cmd,cwd=extension,env=dict(os.environ),stdout=stream,stderr=subprocess.STDOUT,timeout=180)
    outputs={str(f):sha(f) for f in (out/'tests').rglob('*') if f.is_file()}
    for f,h in inputs.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=not r.returncode,returncode=r.returncode,command=cmd,inputs=inputs,outputs=outputs,log=str(log),logSha256=sha(log),noEmitOnError=True))
    assert not r.returncode,log
    print(json.dumps(dict(passed=True,outputs=len(outputs))))


if __name__=='__main__':main()
