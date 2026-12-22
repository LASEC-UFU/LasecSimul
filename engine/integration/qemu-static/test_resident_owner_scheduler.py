"""Focused resident-owner and legacy Scheduler regressions with both compilers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,concurrent.futures,json,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment
def main():
    if not __debug__:raise SystemExit('Scheduler verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    paths=[ROOT/name for name in ('core/src/simulation/Scheduler.cpp','core/src/simulation/Scheduler.hpp','core/test/core/simulation/SchedulerOwnerRetentionTest.cpp','test/core/simulation/SchedulerTest.cpp')]
    bindings={str(path):sha(path) for path in paths};save(a.output/'inputs.json',bindings)
    for path in paths:
        target=a.output/'sources'/path.relative_to(ROOT);target=target.with_name(target.name+'.txt');target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(path,target)
    msvc=vc_environment();gcc=dict(os.environ);gcc['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+gcc['PATH']
    incs=[ROOT/name for name in ('core/include','core/src','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include')]
    def run(item):
        compiler,name,source=item;folder=a.output/(compiler+'-'+name);folder.mkdir();exe=folder/'test.exe'
        if compiler=='msvc':
            cmd=[shutil.which('cl',path=msvc['PATH']),'/nologo','/std:c++20','/EHsc','/O2',*['/I'+str(path) for path in incs],str(source),str(paths[0]),'/Fe'+str(exe),'/Fo'+str(folder)+'/'];env=msvc
        else:cmd=['C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe','-std=c++20','-O2','-static',*['-I'+str(path) for path in incs],str(source),str(paths[0]),'-o',str(exe)];env=gcc
        save(folder/'command.json',dict(command=cmd))
        with (folder/'build.log').open('wb') as log:result=subprocess.run(cmd,env=env,cwd=folder,stdout=log,stderr=subprocess.STDOUT)
        record=dict(command=cmd,buildCode=result.returncode);save(folder/'result.json',record);assert not result.returncode,(compiler,name,'build')
        with (folder/'run.log').open('wb') as log:result=subprocess.run([str(exe)],env=env,cwd=folder,stdout=log,stderr=subprocess.STDOUT,timeout=35)
        record['runCode']=result.returncode;save(folder/'result.json',record);assert not result.returncode,(compiler,name,'run');return compiler+'-'+name
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:results=list(pool.map(run,[(c,n,source) for c in ('msvc','gcc') for n,source in [('retained',paths[2]),('legacy',paths[3])]]))
    for name,digest in bindings.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,results=results));print(json.dumps(dict(passed=True,output=str(a.output))))
if __name__=='__main__':main()
