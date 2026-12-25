# SPDX-License-Identifier: GPL-3.0-or-later
"""Link the real Core main with F411 creation and descriptor binding."""
import argparse
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('parent','graph','campaign','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    parent=json.loads(a.parent.read_text());graph=json.loads(a.graph.read_text());assert parent['passed'] and graph['passed']
    campaign=a.campaign.resolve();factory=ROOT/'core/src/mcu/lqemu/CheckedMcuFactory.cpp'
    historical={factory:campaign/'before/core/src/mcu/lqemu/CheckedMcuFactory.cpp',
        ROOT/'core/src/mcu/lqemu/CheckedStm32GpioAdapter.cpp':campaign/'before/core/src/mcu/lqemu/CheckedStm32GpioAdapter.cpp',
        ROOT/'fpga/ghdl-vpi/lasecsimul_vpi.c':campaign/'historical/fpga/ghdl-vpi/lasecsimul_vpi.c',
        ROOT/'core/src/fpga/GhdlArenaBridge.cpp':campaign/'historical/core/src/fpga/GhdlArenaBridge.cpp',
        ROOT/'core/test/core/mcu/CheckedCpuServiceTest.cpp':campaign/'historical/core/test/core/mcu/CheckedCpuServiceTest.cpp'}
    protected={str(a.parent.resolve()):sha(a.parent),str(a.graph.resolve()):sha(a.graph)};bindings=[]
    for report in (parent,graph):
        for group in ('inputs','protected','artifacts'):
            for name,digest in report[group].items():
                file=Path(name).resolve()
                if sha(file)!=digest:
                    assert file in historical and sha(historical[file])==digest,name
                    protected[str(historical[file])]=digest;bindings.append(dict(recordedPath=name,snapshot=str(historical[file]),sha256=digest,executed=False))
                else:protected[str(file)]=digest
    for file in Path(parent['sourceRoot']).rglob('*'):
        if file.is_file():assert file.read_bytes()==(ROOT/file.relative_to(parent['sourceRoot'])).read_bytes()
    database=Path(graph['builds']['msvc']['path'])/'compile_commands.json';protected[str(database)]=sha(database)
    rows=json.loads(database.read_text())
    inputs={str(factory):sha(factory),str(Path(__file__).resolve()):sha(__file__)}
    env=vc_environment();commands=[];compiled=[]
    def run(name,argv,cwd):
        log=out/(name+'.log')
        with log.open('wb') as stream:result=subprocess.run(argv,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=argv,cwd=str(cwd),returncode=result.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);text=log.read_text(errors='replace');assert not result.returncode,(name,text[-3000:]);return text
    for name,object_name in (('CheckedMcuFactory.cpp','F411Factory.obj'),('CheckedStm32GpioAdapter.cpp','F411Stm32.obj')):
        original=factory.with_name(name);inputs[str(original)]=sha(original)
        row=next(row for row in rows if Path(row['file']).resolve()==original)
        source=out/name;shutil.copy2(original,source)
        command=[x[1:-1] if x.startswith('"') and x.endswith('"') else x for x in shlex.split(row['command'],posix=False)]
        assert command[-2]=='-c' and Path(command[-1]).resolve()==original;command[-1]=str(source)
        command=['/Fo'+str(out/object_name) if x.startswith('/Fo') else '/Fd'+str(out/(object_name+'.pdb')) if x.startswith('/Fd') else x for x in command]
        command.insert(1,'/I'+str(factory.parent));command.insert(1,'/showIncludes');inputs[command[0]]=sha(command[0])
        text=run('compile-'+Path(name).stem,command,out)
        for line in text.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        compiled.extend((source,out/object_name))
    link=list(next(row['command'] for row in parent['commands'] if row['name']=='link-main'))
    objects=[Path(x).resolve() for x in link if x.endswith('.obj')];assert len(objects)==85
    assert all(str(file) in protected and sha(file)==protected[str(file)] for file in objects)
    executable=out/'lasecsimul-core.exe';mapfile=out/'core.map'
    link=[('/OUT:'+str(executable)) if x.startswith('/OUT:') else '/PDB:'+str(out/'core.pdb') if x.startswith('/PDB:') else '/IMPLIB:'+str(out/'core.lib') if x.startswith('/IMPLIB:') else x for x in link]
    link.extend([str(out/'F411Factory.obj'),str(out/'F411Stm32.obj'),'/MAP:'+str(mapfile)]);inputs[link[0]]=sha(link[0]);run('link-core',link,out)
    body=mapfile.read_text(errors='replace');selected=[line for line in body.splitlines() if 'registerCheckedMcuFactory' in line and 'F411Factory.obj' in line]
    assert selected and not re.search(r'lqemu_checked_host[^\s]*:CheckedMcuFactory\.cpp\.obj',body,re.I)
    adapter=[line for line in body.splitlines() if 'makeCheckedStm32DmaAdapter' in line and 'F411Stm32.obj' in line]
    assert adapter and not re.search(r'lqemu_checked_host[^\s]*:CheckedStm32GpioAdapter\.cpp\.obj',body,re.I)
    save(out/'factory-selection.json',dict(passed=True,mapSha256=sha(mapfile),selected=selected,adapter=adapter,oldArchiveFactorySelected=False,oldArchiveStm32Selected=False))
    for file in Path(parent['core']).parent.glob('*.dll'):
        inputs[str(file)]=sha(file);shutil.copy2(file,out/file.name)
    artifacts={str(file):sha(file) for file in (executable,*compiled,out/'factory-selection.json',*out.glob('*.dll'))}
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,core=str(executable),
        historicalSourceBindings=bindings,compiledFactoryUnits=1,compiledAdapterUnits=1,reusedMainObjects=85,existingBridgeArchiveReused=True,
        oldArchiveFactorySelected=False,realApplicationEntrypoint=True,cleanBuild=False,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,core=str(executable),reusedMainObjects=85,compiledFactoryUnits=1)))


if __name__=='__main__':main()
