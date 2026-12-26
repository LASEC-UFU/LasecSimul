"""Rebuild AVR providers and run the full portable Engine corpus on both toolchains.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import uuid
from test_service_api import ROOT, sha, save, vc_environment


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.reference=a.reference.resolve();prior=json.loads(a.reference.read_text(encoding='utf-8'));assert prior['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);protected={str(a.reference):sha(a.reference)};commands=[];artifacts={};builds={}
    names=subprocess.check_output(['git','ls-files','engine'],cwd=ROOT,text=True).splitlines()+['engine/tests/avr_multiply_test.c']
    inputs={str(Path(__file__).resolve()):sha(__file__)}
    for name in sorted(set(names)):
        file=ROOT/name
        if not file.is_file():continue
        inputs[str(file)]=sha(file);copy=out/'source'/name;copy.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(file,copy)
    for model in ('atmega328p','atmega32u4'):
        file=a.reference.parent/(model+'.lqchip');assert sha(file)==prior['artifacts'][str(file)];protected[str(file)]=sha(file)
        copy=out/file.name;shutil.copy2(file,copy);artifacts[str(copy)]=sha(copy)
    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else vc_environment();env['VSLANG']='1033'
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        cache=Path(prior['builds'][compiler]['engine']);build=out/(compiler+'-engine')
        for file in cache.rglob('*'):
            if file.is_file():protected[str(file)]=sha(file)
        shutil.copytree(cache,build,copy_function=shutil.copy2);cfg=build/'CMakeCache.txt';cfg.rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));cfg.write_bytes(b'')
        config=next(r['command'].copy() for r in prior['commands'] if r['name']==compiler+'-engine-configure');config[config.index('-B')+1]=str(build)
        for name,cmd in [('configure',config),('build',['cmake','--build',str(build),'--parallel','1']),('ctest',['ctest','--test-dir',str(build),'--output-on-failure','-j','1'])]:
            log=out/(compiler+'-'+name+'.log')
            with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=600)
            commands.append(dict(name=compiler+'-'+name,command=cmd,returncode=r.returncode,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
            assert not r.returncode,log
        builds[compiler]=dict(engine=str(build));dll=build/'lqemu-cpu-avr.dll';artifacts[str(dll)]=sha(dll)
        artifacts[str(out/(compiler+'-ctest.log'))]=sha(out/(compiler+'-ctest.log'))
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,builds=builds,
        compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,toolchains=2)))


if __name__=='__main__':main()
