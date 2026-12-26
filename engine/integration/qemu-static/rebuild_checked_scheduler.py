# SPDX-License-Identifier: GPL-3.0-or-later
"""Rebuild one Scheduler unit with unchanged, hash-bound consumer objects."""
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
    for name in ('core','tests','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();core=json.loads(a.core.read_text());tests=json.loads(a.tests.read_text());assert core['passed'] and tests['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(file.resolve()):sha(file) for file in (a.core,a.tests,a.before,Path(__file__))};protected={};bindings=[]
    original=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp'
    for report,path in ((core,a.core),(tests,a.tests)):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():
                current=Path(file).resolve()
                if sha(current)!=digest:
                    snapshot=a.before if current==original else path.parent/'core_scheduler_io_admission.cpp'
                    assert current in {original,ROOT/'engine/tests/core_scheduler_io_admission.cpp'} and sha(snapshot)==digest,file
                    protected[str(snapshot.resolve())]=digest;bindings.append(dict(recordedPath=file,snapshot=str(snapshot.resolve()),sha256=digest))
                else:protected[str(current)]=digest
    env=vc_environment();commands=[]
    def run(name,command):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(out),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace');assert not r.returncode,(name,body[-3000:]);return body
    source=out/original.name;shutil.copy2(original,source);inputs[str(original)]=sha(original);obj=out/'CheckedCpuScheduler.cpp.obj'
    compile=list(next(row['command'] for row in core['commands'] if row['name']=='compile-CheckedCpuScheduler.cpp'));compile[-1]=str(source)
    compile=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/'scheduler.pdb') if v.startswith('/Fd') else v for v in compile]
    body=run('compile-CheckedCpuScheduler.cpp',compile)
    for line in body.splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
    products=[];reuse={}
    for name,report in (('lasecsimul-core',core),('scheduler-io-admission',tests)):
        link=list(next(row['command'] for row in report['commands'] if row['name']=='link-'+name))
        previous=next(v for v in link if v.endswith('CheckedCpuScheduler.cpp.obj'));link[link.index(previous)]=str(obj)
        for file in link:
            if file.endswith('.obj') and file!=str(obj):assert sha(file)==protected[str(Path(file).resolve())],file
        reuse[name]=sum(v.endswith('.obj') and v!=str(obj) for v in link)
        exe=out/(name+'.exe');link=['/OUT:'+str(exe) if v.startswith('/OUT:') else '/PDB:'+str(out/(name+'.pdb')) if v.startswith('/PDB:') else '/IMPLIB:'+str(out/(name+'.lib')) if v.startswith('/IMPLIB:') else '/MAP:'+str(out/(name+'.map')) if v.startswith('/MAP:') else v for v in link]
        run('link-'+name,link);products.append(exe)
        body=(out/(name+'.map')).read_text(errors='replace');assert any('?account@CheckedCpuScheduler' in line and 'CheckedCpuScheduler.cpp.obj' in line and 'lqemu_checked_host' not in line for line in body.splitlines())
    for file in a.core.parent.glob('*.dll'):
        protected[str(file.resolve())]=sha(file);shutil.copy2(file,out/file.name)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in (source,obj,*products)}
    template=next(row['command'] for row in tests['commands'] if row['name']=='compile-core_scheduler_io_admission.cpp')
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        historicalSourceBindings=bindings,core=str(out/'lasecsimul-core.exe'),test=str(out/'scheduler-io-admission.exe'),
        testCompileTemplate=template,compiledProductUnits=1,reusedObjects=reuse,compilerJobs=1,fullBuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,reused= reuse)))


if __name__=='__main__':main()
