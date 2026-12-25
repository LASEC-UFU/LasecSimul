# SPDX-License-Identifier: GPL-3.0-or-later
"""Recompile all Core translation units including the changed Scheduler header."""
import argparse
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('parent','graph','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();parent=json.loads(a.parent.read_text());graph=json.loads(a.graph.read_text());assert parent['passed'] and graph['passed']
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.parent,a.graph,Path(__file__))};protected={};bindings=[];commands=[]
    historical={ROOT/'core/src/mcu/lqemu'/name:a.before/('before-'+name) for name in ('CheckedCpuScheduler.cpp','CheckedCpuScheduler.hpp')}
    historical[ROOT/'engine/tests/core_io_admission.cpp']=a.parent.parent/'core_io_admission.cpp'
    for group in ('inputs','protected','artifacts'):
        for file,digest in parent[group].items():
            path=Path(file).resolve()
            if sha(path)!=digest:
                snapshot=historical[path].resolve();assert sha(snapshot)==digest,file
                protected[str(snapshot)]=digest;bindings.append(dict(recordedPath=file,snapshot=str(snapshot),sha256=digest))
            else:protected[str(path)]=digest
    database=Path(graph['builds']['msvc']['path'])/'compile_commands.json';inputs[str(database)]=sha(database);rows=json.loads(database.read_text())
    env=vc_environment()
    def run(name,command):
        log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(out),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace');assert not r.returncode,(name,body[-3500:]);return body
    units=('CheckedCpuScheduler.cpp','McuComponentChecked.cpp','SessionChecked.cpp','core_scheduler_io_admission.cpp');objects=[];sources=[]
    for name in units:
        original=ROOT/('engine/tests' if name.startswith('core_') else 'core/src/mcu/lqemu')/name
        template=ROOT/'core/src/mcu/lqemu'/('CheckedCpuScheduler.cpp' if name.startswith('core_') else name)
        row=next(row for row in rows if Path(row['file']).resolve()==template)
        command=[v[1:-1] if v.startswith('"') and v.endswith('"') else v for v in shlex.split(row['command'],posix=False)]
        source=out/name;shutil.copy2(original,source);sources.append(source);inputs[str(original)]=sha(original)
        obj=out/(name+'.obj');objects.append(obj);command[-1]=str(source)
        command=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if v.startswith('/Fd') else v for v in command]
        command[1:1]=['/I'+str(ROOT/'core/src/mcu/lqemu'),'/showIncludes'];inputs[command[0]]=sha(command[0])
        body=run('compile-'+name,command)
        for line in body.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
    link=list(next(row['command'] for row in parent['commands'] if row['name']=='link-lasecsimul-core'))
    main_objects=[Path(v).resolve() for v in link if v.endswith('.obj')];assert len(main_objects)==89
    for path in main_objects:assert sha(path)=={**protected,**inputs}[str(path)],path
    products=[]
    for name,test in (('lasecsimul-core',False),('scheduler-io-admission',True)):
        exe=out/(name+'.exe');mapfile=out/(name+'.map')
        command=['/OUT:'+str(exe) if v.startswith('/OUT:') else '/PDB:'+str(out/(name+'.pdb')) if v.startswith('/PDB:') else '/IMPLIB:'+str(out/(name+'.lib')) if v.startswith('/IMPLIB:') else v for v in link if not v.startswith('/MAP:')]
        if test:
            entry=next(v for v in command if v.endswith('.obj') and Path(v).name=='main.obj');command.remove(entry);command.append(str(objects[-1]))
        command += [str(v) for v in objects[:-1]]+['/MAP:'+str(mapfile)];inputs[command[0]]=sha(command[0]);run('link-'+name,command);products.append(exe)
        body=mapfile.read_text(errors='replace')
        for symbol,obj in (('runAdmitted','CheckedCpuScheduler.cpp.obj'),('loadCheckedMcu','SessionChecked.cpp.obj')):
            if test and obj=='SessionChecked.cpp.obj':continue # unused application entrypoints are discarded
            assert any(symbol in line and obj in line for line in body.splitlines()),symbol
        for old in units[:-1]:assert not re.search(r'lqemu_checked_host[^\s]*:'+re.escape(old)+r'\.obj',body,re.I),old
    for file in a.parent.parent.glob('*.dll'):
        protected[str(file.resolve())]=sha(file);shutil.copy2(file,out/file.name);products.append(out/file.name)
    artifacts={str(file):sha(file) for file in (*products,*objects,*sources)}
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,historicalSourceBindings=bindings,
        core=str(out/'lasecsimul-core.exe'),test=str(out/'scheduler-io-admission.exe'),compilerJobs=1,compiledProductUnits=3,compiledTestUnits=1,
        reusedMainObjects=89,fullBuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,core=str(out/'lasecsimul-core.exe'))))


if __name__=='__main__':main()
