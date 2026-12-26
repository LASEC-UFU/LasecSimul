"""Build the current official Core main in an isolated development-cache copy.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import uuid
from test_service_api import ROOT, sha, save, vc_environment


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--cache-root',type=Path)
    a=p.parse_args();prior=json.loads(a.reference.read_text(encoding='utf-8'));assert prior['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);cache=a.cache_root.resolve() if a.cache_root else Path(prior['builds']['msvc']['core'])
    protected={str(a.reference.resolve()):sha(a.reference)}
    for file in cache.rglob('*'):
        if file.is_file():protected[str(file)]=sha(file)
    inputs={str(Path(__file__).resolve()):sha(__file__)}
    names=subprocess.check_output(['git','ls-files','--cached','--others','--exclude-standard','--','core','engine/cpu','engine/ip','engine/signal','project/schema/block-library'],cwd=ROOT,text=True).splitlines()
    for name in names:
        file=ROOT/name
        if not file.is_file():continue
        inputs[str(file)]=sha(file);copy=out/'source'/name;copy.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(file,copy)
    build=out/'core';shutil.copytree(cache,build,copy_function=shutil.copy2)
    cfg=build/'CMakeCache.txt';cfg.rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'));cfg.write_bytes(b'')
    configure=next(r['command'].copy() for r in prior['commands'] if r['name']=='msvc-core-configure');configure[configure.index('-B')+1]=str(build)
    env=vc_environment();env['VSLANG']='1033';env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    commands=[]
    for name,cmd in [('configure',configure),('build-main',['cmake','--build',str(build),'--target','lasecsimul-core','--parallel','1'])]:
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=1800)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert not r.returncode,log
    executable=build/'lasecsimul-core.exe';assert executable.is_file()
    artifacts={str(f):sha(f) for f in [executable,build/'compile_commands.json',build/'lqemu_checked_host.lib',*build.rglob('*.obj')]}
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        core=str(executable),productionMain=True,developmentCacheUsed=True,cleanBuild=False,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,core=str(executable),productionMain=True)))


if __name__=='__main__':main()
