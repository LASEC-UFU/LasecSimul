"""Assemble the real Core entrypoint and normal VPI build in a private bundle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def arguments(row):
    return [v[1:-1] if v.startswith('"') and v.endswith('"') else v for v in shlex.split(row['command'],posix=False)]


def signature(row):
    args=arguments(row)
    assert args[-2]=='-c'
    return [v for v in args[:-2] if not v.startswith(('/Fo','/Fd'))]


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core-report','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    core=json.loads(a.core_report.read_text());assert core['passed']
    protected={str(a.core_report.resolve()):sha(a.core_report)}
    for group in ('inputs','protected','artifacts'):
        for name,h in core[group].items():assert sha(name)==h,name;protected[name]=h
    build=Path(core['builds']['msvc']['path'])
    database=build/'compile_commands.json'
    rows=json.loads(database.read_text())
    main_rows=[r for r in rows if '/lasecsimul-core.dir/' in r['output'].replace('\\','/')]
    common={Path(r['file']).resolve():r for r in rows if '/lasecsimul_test_common.dir/' in r['output'].replace('\\','/')}
    assert len(main_rows)==85 and len(common)==80
    files=[Path(__file__).resolve(),Path(__file__).with_name('test_service_api.py'),ROOT/'scripts/fpga-runtime-pair.js',
        ROOT/'scripts/build-fpga-vpi.js',ROOT/'scripts/test-fpga-runtime-pair.js',ROOT/'scripts/test-development-flow.js']
    inputs={str(f):sha(f) for f in files};artifacts={};commands=[];reused=[];compiled=[]
    own=out/'source';own.mkdir()
    for f in files:shutil.copy2(f,own/f.name)
    env=vc_environment();env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    def run(name,cmd,cwd=ROOT):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        text=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==0,(name,text[-3000:]);return text
    node=Path(shutil.which('node',path=env['PATH']));inputs[str(node)]=sha(node)
    run('receipt-controls',[node,ROOT/'scripts/test-fpga-runtime-pair.js',out/'receipt-controls.json'])
    run('development-flow',[node,ROOT/'scripts/test-development-flow.js'])
    extension=out/'extension with spaces';bundle=extension/'bundled'
    vpi_dir=bundle/'fpga/ghdl-vpi/build/win-x64'
    run('normal-vpi-build',[node,ROOT/'scripts/build-fpga-vpi.js','--out-dir',vpi_dir])
    directory=out/'entrypoint objects';directory.mkdir()
    objects=[]
    for row in main_rows:
        source=Path(row['file']).resolve()
        if source in common:
            reference=common[source];assert signature(row)==signature(reference),source
            obj=Path(reference['output']);assert sha(obj)==core['artifacts'][str(obj)]
            objects.append(obj);reused.append(dict(source=str(source),object=str(obj),sha256=sha(obj),compileOptionsEqual=True))
            continue
        assert sha(source)==core['inputs'][str(source)],source
        inputs[str(source)]=sha(source);shutil.copy2(source,own/source.name)
        obj=directory/(source.stem+'.obj');args=arguments(row)
        args=[('/Fo'+str(obj)) if v.startswith('/Fo') else ('/Fd'+str(directory)+'/') if v.startswith('/Fd') else v for v in args]
        args.insert(1,'/showIncludes');inputs[args[0]]=sha(args[0])
        text=run('compile-'+source.stem,args,Path(row['directory']))
        for line in text.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        artifacts[str(obj)]=sha(obj);objects.append(obj);compiled.append(dict(source=str(source),object=str(obj),sha256=sha(obj)))
    assert len(reused)==80 and len(compiled)==5 and len(objects)==85
    section=(build/'build.ninja').read_text().split('build lasecsimul-core.exe:')[1].split('\nbuild ')[0]
    libraries=section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
    libraries=[str(build/v) if (build/v).is_file() else v for v in libraries]
    executable=bundle/'core/build/Release/lasecsimul-core.exe';executable.parent.mkdir(parents=True)
    linker=Path(shutil.which('link',path=env['PATH']));inputs[str(linker)]=sha(linker)
    run('link-real-core',[linker,'/nologo','/machine:x64','/INCREMENTAL:NO','/subsystem:console','/OUT:'+str(executable),
        '/IMPLIB:'+str(directory/'core.lib'),'/PDB:'+str(directory/'core.pdb'),*objects,*libraries])
    # The source graph/objects above are verified; this is an incremental real
    # application assembly, not a clean build or a wrapper with a substitute main.
    run('core-receipt',[node,'-e','require(process.argv[1]).writeReceipt(process.argv[2],"core",process.argv[3]);',
        ROOT/'scripts/fpga-runtime-pair.js',ROOT,executable])
    vpi=vpi_dir/'lasecsimul_vpi.dll'
    run('verify-pair',[node,'-e','console.log(JSON.stringify(require(process.argv[1]).verifyPair(process.argv[2],process.argv[3],process.argv[4])));',
        ROOT/'scripts/fpga-runtime-pair.js',ROOT,executable,vpi])
    for file in [executable,vpi,*vpi_dir.glob('*.json'),*vpi_dir.glob('*.dll'),Path(str(executable)+'.fpga-pair.json')]:artifacts[str(file)]=sha(file)
    for name,h in {**inputs,**protected,**artifacts}.items():assert sha(name)==h,name
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        extensionRoot=str(extension),core=str(executable),vpi=str(vpi),reusedCommonObjects=reused,compiledMainUnits=compiled,
        mainSourceCount=85,realApplicationEntrypoint=True,incrementalAssembly=True,cleanBuild=False,
        normalVpiBuildScript=True,compilerJobs=1,testsSequential=True,acceptedArtifactsOverwritten=False,fullReleaseComplete=False))
    print(json.dumps(dict(passed=True,core=str(executable),vpi=str(vpi),reused=80,compiled=5)))


if __name__=='__main__':main()
