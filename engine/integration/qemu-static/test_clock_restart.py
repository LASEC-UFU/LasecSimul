"""Focused Clock/reset contract on the real Scheduler, both compilers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--before',action='store_true');a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    paths=[ROOT/'core/test/core/simulation/ClockRestartTest.cpp',ROOT/'core/src/simulation/Scheduler.cpp',ROOT/'core/src/components/sources/Clock.hpp',ROOT/'core/src/mcu/ConsumerTrace.hpp',Path(__file__).resolve()]
    paths += list((ROOT/'core/include').rglob('*.hpp'))+list((ROOT/'core/src/simulation').glob('*.hpp'))
    inputs={str(f):sha(f) for f in paths};save(out/'inputs.json',inputs)
    for f in paths[:3]:shutil.copyfile(f,out/(f.name+'.txt'))
    project=out/'project';project.mkdir();q=lambda f:'"'+f.resolve().as_posix()+'"'
    (project/'CMakeLists.txt').write_bytes(('cmake_minimum_required(VERSION 3.20)\nproject(ClockRestart CXX)\nset(CMAKE_CXX_STANDARD 20)\nadd_executable(clock '+q(paths[0])+' '+q(paths[1])+')\ntarget_include_directories(clock PRIVATE '+q(ROOT/'core/src')+' '+q(ROOT/'core/include')+')\ntarget_compile_definitions(clock PRIVATE NOMINMAX)\nif(MSVC)\ntarget_compile_options(clock PRIVATE /EHsc)\nendif()\n').encode())
    commands=[];artifacts={}
    for compiler in (['msvc'] if a.before else ['gcc','msvc']):
        env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH'];cc=shutil.which('cl' if compiler=='msvc' else 'g++',path=env['PATH']);inputs[cc]=sha(cc);build=out/compiler
        calls=[('configure',['cmake','-S',str(project),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_COMPILER='+cc],0),('build',['cmake','--build',str(build),'--parallel','2'],0),('run',[str(build/'clock.exe')],1 if a.before else 0)]
        for name,cmd,expected in calls:
            cmd[0]=shutil.which(cmd[0],path=env['PATH']) or cmd[0]
            with (out/(compiler+'-'+name+'.log')).open('wb') as log:r=subprocess.run(cmd,env=env,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,timeout=120 if name!='run' else 30)
            commands.append(dict(name=compiler+'-'+name,command=cmd,returncode=r.returncode,expected=expected));save(out/'commands.json',commands);assert r.returncode==expected,(compiler,name)
        text=(out/(compiler+'-run.log')).read_text();assert ('scheduler.pendingEventCount()==1' in text) if a.before else ('ClockRestart epochs=20 exactEdge=500000' in text)
        artifacts[str(build/'clock.exe')]=sha(build/'clock.exe')
    for f,h in {**inputs,**artifacts}.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,expectedOldFailure=a.before,inputs=inputs,artifacts=artifacts,commands=commands))
    print(json.dumps(dict(passed=True,before=a.before,output=str(out))))
if __name__=='__main__':main()
