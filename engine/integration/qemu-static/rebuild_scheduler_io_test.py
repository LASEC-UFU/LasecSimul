# SPDX-License-Identifier: GPL-3.0-or-later
"""Recompile only the Scheduler test against verified, unchanged product objects."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--core',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();core=json.loads(a.core.read_text());assert core['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    original=ROOT/'engine/tests/core_scheduler_io_admission.cpp';frozen=a.core.parent/original.name
    inputs={str(a.core.resolve()):sha(a.core),str(Path(__file__).resolve()):sha(__file__)};protected={};bindings=[];commands=[];env=vc_environment()
    for group in ('inputs','protected','artifacts'):
        for file,digest in core[group].items():
            path=Path(file).resolve()
            if sha(path)!=digest:
                assert path==original and sha(frozen)==digest,file
                protected[str(frozen.resolve())]=digest;bindings.append(dict(recordedPath=file,snapshot=str(frozen.resolve()),sha256=digest))
            else:protected[str(path)]=digest
    source=out/original.name;shutil.copy2(original,source);inputs[str(original)]=sha(original)
    def run(name,command):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(out),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace');assert not r.returncode,(name,body[-3000:]);return body
    compile=list(next(row['command'] for row in core['commands'] if row['name']=='compile-core_scheduler_io_admission.cpp'))
    obj=out/'test.obj';compile[-1]=str(source)
    compile=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/'test.pdb') if v.startswith('/Fd') else v for v in compile]
    body=run('compile-core_scheduler_io_admission.cpp',compile)
    for line in body.splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
    link=list(next(row['command'] for row in core['commands'] if row['name']=='link-scheduler-io-admission'))
    previous=next(v for v in link if v.endswith('core_scheduler_io_admission.cpp.obj'));link[link.index(previous)]=str(obj)
    exe=out/'scheduler-io-admission.exe'
    link=['/OUT:'+str(exe) if v.startswith('/OUT:') else '/PDB:'+str(out/'link.pdb') if v.startswith('/PDB:') else '/IMPLIB:'+str(out/'test.lib') if v.startswith('/IMPLIB:') else '/MAP:'+str(out/'test.map') if v.startswith('/MAP:') else v for v in link]
    run('link-scheduler-io-admission',link)
    for file in a.core.parent.glob('*.dll'):
        protected[str(file.resolve())]=sha(file);shutil.copy2(file,out/file.name)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in (source,obj,exe)}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,historicalSourceBindings=bindings,
        core=core['core'],test=str(exe),productObjectsReused=True,testUnitsCompiled=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,test=str(exe))))


if __name__=='__main__':main()
