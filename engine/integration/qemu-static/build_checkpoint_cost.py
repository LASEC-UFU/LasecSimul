"""Build a private cost client using hash-verified current Core objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import concurrent.futures
import json
from pathlib import Path
import shutil
import subprocess
from native_packet_sdk import environment,sha,save
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,vc_environment


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','native','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();reference=json.loads(a.reference.read_text());native=json.loads(a.native.read_text())
    assert reference['passed'] and reference['functionalProcesses']==82;verify(native)
    protected={str(a.reference.resolve()):sha(a.reference),str(a.native.resolve()):sha(a.native)}
    for group in ('inputs','closures','artifacts'):
        for file,digest in reference[group].items():assert sha(file)==digest,file;protected[file]=digest
    assert sha(native['provider'])==reference['inputs'][native['provider']]
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    source=ROOT/'engine/tests/core_checked_checkpoint_cost.cpp'
    inputs={str(f.resolve()):sha(f) for f in (source,Path(__file__),Path(__file__).with_name('test_service_api.py'),Path(__file__).with_name('prepare_provider_resources.py'))}
    def build(label):
        folder=out/label;folder.mkdir();commands=[];artifacts={};closures={}
        env=environment(Path(native['sdkRoot'])) if label=='gcc' else vc_environment();env['VSLANG']='1033'
        row=next(row for row in reference['commands'] if row['name']==label+'-compile-nativecommit')
        compiler=Path(row['command'][0]);assert sha(compiler)==reference['inputs'][str(compiler)]
        obj=folder/'cost.obj';dep=folder/'cost.deps';exe=folder/'cost.exe'
        old_source=ROOT/'engine/tests/core_checked_accepted_commit.cpp'
        old_folder=a.reference.resolve().parent/label
        command=[]
        for value in row['command']:
            if value==str(old_source):value=str(source)
            elif value.startswith('/Fo'):value='/Fo'+str(obj)
            elif value==str(old_folder/'nativecommit.obj'):value=str(obj)
            elif value==str(old_folder/'nativecommit.deps'):value=str(dep)
            command.append(value)
        assert str(source) in command
        def run(name,argv):
            argv=list(map(str,argv));log=folder/(name+'.log')
            with log.open('wb') as stream:r=subprocess.run(argv,cwd=folder,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
            commands.append(dict(name=label+'-'+name,command=argv,cwd=str(folder),returncode=r.returncode,log=str(log)));artifacts[str(log)]=sha(log)
            save(folder/'commands.json',commands);assert not r.returncode,log
        run('compile',command)
        files=dependencies(dep.read_bytes(),folder) if label=='gcc' else [source,*map(Path,json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes'])]
        for file in files:closures[str(file.resolve())]=sha(file)
        reused=[old_folder/(kind+'.obj') for kind in ('scheduler','session','service')]
        for file in reused:assert sha(file)==reference['artifacts'][str(file)]
        flags=['-municode','-static-libgcc','-static-libstdc++',obj,*reused,'-o',exe] if label=='gcc' else ['/nologo',obj,*reused,'/Fe'+str(exe)]
        run('link',[compiler,*flags])
        for file in (obj,dep,exe):artifacts[str(file)]=sha(file)
        return dict(executable=str(exe),commands=commands,artifacts=artifacts,closures=closures,reusedObjects={str(file):sha(file) for file in reused})
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:results=list(pool.map(build,('gcc','msvc')))
    report=dict(passed=True,inputs=inputs,protected=protected,artifacts={},closures={},reusedObjects={},commands=[],executables={})
    for label,result in zip(('gcc','msvc'),results):
        report['executables'][label]=result['executable'];report['commands'].extend(result['commands'])
        for group in ('artifacts','closures','reusedObjects'):report[group].update(result[group])
    for group in ('inputs','protected','artifacts','closures','reusedObjects'):
        for file,digest in report[group].items():assert sha(file)==digest,file
    for file in set(inputs)|set(report['closures']):
        path=Path(file)
        if path.is_relative_to(ROOT):
            copy=out/'source'/path.relative_to(ROOT);copy.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(path,copy)
    report.update(compiledUnits=2,productUnitsRebuilt=0,reusedCoreObjects=6,nativeProvider=native['provider'],nativeProviderSha256=native['providerSha256'],sdkRoot=native['sdkRoot'])
    save(out/'report.json',report);print(json.dumps(dict(passed=True,compiledUnits=2,reusedCoreObjects=6)))

if __name__=='__main__':main()
