# SPDX-License-Identifier: GPL-3.0-or-later
"""Link the real main and a Core session client with optional admission loading."""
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
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('parent','graph','before','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    parent=json.loads(args.parent.read_text());graph=json.loads(args.graph.read_text());assert parent['passed'] and graph['passed']
    inputs={str(file.resolve()):sha(file) for file in (args.parent,args.graph,Path(__file__))};protected={};bindings=[]
    mutable={ROOT/'core/src/mcu/lqemu'/name for name in ('CheckedCpuSession.cpp','CheckedCpuSession.hpp','CheckedCpuService.cpp','CheckedCpuService.hpp')}
    for group in ('inputs','protected','artifacts'):
        for file,digest in parent[group].items():
            path=Path(file).resolve()
            if sha(path)!=digest:
                assert path in mutable,file
                before=args.before/path.relative_to(ROOT);assert sha(before)==digest,file
                protected[str(before.resolve())]=digest;bindings.append(dict(recordedPath=file,snapshot=str(before.resolve()),sha256=digest,executed=False))
            else:protected[str(path)]=digest
    database=Path(graph['builds']['msvc']['path'])/'compile_commands.json';inputs[str(database)]=sha(database);rows=json.loads(database.read_text())
    env=vc_environment();commands=[];compiled=[]

    def run(name,argv):
        log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(argv,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=argv,cwd=str(out),returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace');assert not result.returncode,(name,body[-3000:]);return body

    source_dir=ROOT/'core/src/mcu/lqemu';template=None
    for source_name,object_name in (('CheckedCpuSession.cpp','AdmissionSession.obj'),('CheckedCpuService.cpp','AdmissionService.obj'),('core_io_admission.cpp','AdmissionTest.obj')):
        original=source_dir/source_name if source_name!='core_io_admission.cpp' else ROOT/'engine/tests'/source_name
        if template is None or source_name!='core_io_admission.cpp':
            row=next(row for row in rows if Path(row['file']).resolve()==original);template=row
        else:row=template
        source=out/source_name;shutil.copy2(original,source);inputs[str(original)]=sha(original)
        command=[value[1:-1] if value.startswith('"') and value.endswith('"') else value for value in shlex.split(row['command'],posix=False)]
        assert command[-2]=='-c';command[-1]=str(source)
        command=['/Fo'+str(out/object_name) if value.startswith('/Fo') else '/Fd'+str(out/(object_name+'.pdb')) if value.startswith('/Fd') else value for value in command]
        command[1:1]=['/I'+str(source_dir),'/showIncludes'];inputs[command[0]]=sha(command[0])
        body=run('compile-'+source_name,command)
        for line in body.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        compiled.extend((source,out/object_name))
    link=list(next(row['command'] for row in parent['commands'] if row['name']=='link-core'))
    original_objects=[Path(value).resolve() for value in link if value.endswith('.obj')];assert len(original_objects)==87
    assert all(protected[str(file)]==sha(file) for file in original_objects)
    products=[]
    for name,test in (('lasecsimul-core',False),('core-io-admission',True)):
        executable=out/(name+'.exe');mapfile=out/(name+'.map')
        command=['/OUT:'+str(executable) if value.startswith('/OUT:') else '/PDB:'+str(out/(name+'.pdb')) if value.startswith('/PDB:') else '/IMPLIB:'+str(out/(name+'.lib')) if value.startswith('/IMPLIB:') else value for value in link if not value.startswith('/MAP:')]
        if test:
            entry=[value for value in command if value.endswith('.obj') and Path(value).name=='main.obj'];assert len(entry)==1
            command.remove(entry[0]);command.append(str(out/'AdmissionTest.obj'))
        command.extend([str(out/'AdmissionSession.obj'),str(out/'AdmissionService.obj'),'/MAP:'+str(mapfile)])
        inputs[command[0]]=sha(command[0]);run('link-'+name,command);products.append(executable)
        if test:
            body=mapfile.read_text(errors='replace')
            for symbol,obj in (('supportsIoAdmission','AdmissionSession.obj'),('ioAdmissionApi','AdmissionService.obj')):
                assert any(symbol in line and obj in line for line in body.splitlines())
            for old in ('CheckedCpuSession','CheckedCpuService'):
                assert not re.search(r'lqemu_checked_host[^\s]*:'+old+r'\.cpp\.obj',body,re.I)
    for file in Path(parent['core']).parent.glob('*.dll'):
        inputs[str(file)]=sha(file);shutil.copy2(file,out/file.name);products.append(out/file.name)
    artifacts={str(file):sha(file) for file in (*products,*compiled)}
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        historicalSourceBindings=bindings,core=str(out/'lasecsimul-core.exe'),test=str(out/'core-io-admission.exe'),
        compiledCppUnits=3,reusedMainObjects=87,realApplicationEntrypoint=True,fullBuild=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,core=str(out/'lasecsimul-core.exe'))))


if __name__=='__main__':main()
