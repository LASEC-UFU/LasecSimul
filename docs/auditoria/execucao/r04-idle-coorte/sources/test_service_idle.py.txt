"""Build actual Core hosts and exercise two-core native idle/timer/IRQ.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess
from pathlib import Path
from test_service_scheduler import ROOT,SOURCES,INCLUDES,closure,vc_environment,sha,save

def main():
    if not __debug__:raise SystemExit('Service idle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider','descriptor','fractional-descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--compiler',choices=('gcc','msvc','both'),default='both');p.add_argument('--smoke',action='store_true')
    p.add_argument('--planned',action='store_true')
    p.add_argument('--modes',nargs='+',choices=('systick','peer-systick','external','peer-external','cancel','timer-cancel'));a=p.parse_args()
    a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False);inputs=closure()
    test=ROOT/'core/test/core/mcu/CheckedCpuServiceIdleTest.cpp';inputs[str(test)]=sha(test);inputs[str(Path(__file__).resolve())]=sha(__file__)
    own=a.output/'own-sources';own.mkdir()
    for source in inputs:
        dest=own/(Path(source).relative_to(ROOT).as_posix()+'.txt');dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(Path(source).read_bytes())
    external={str(p.resolve()):sha(p) for p in (a.provider,a.descriptor,a.fractional_descriptor)};save(a.output/'epoch.json',dict(inputs=inputs,external=external,smoke=a.smoke))
    project=a.output/'project';project.mkdir();lines=['cmake_minimum_required(VERSION 3.20)','project(ServiceIdle LANGUAGES C CXX)','set(CMAKE_C_STANDARD 11)','set(CMAKE_CXX_STANDARD 20)','if(MSVC)','add_compile_options(/EHsc)','endif()',
        'add_executable(idle '+' '.join('"'+p.as_posix()+'"' for p in [*[ROOT/n for n in SOURCES],ROOT/'core/src/simulation/Scheduler.cpp',test])+')',
        'target_include_directories(idle PRIVATE '+' '.join('"'+p.as_posix()+'"' for p in INCLUDES)+')','if(MINGW)','target_link_options(idle PRIVATE -municode)','endif()']
    (project/'CMakeLists.txt').write_bytes(('\n'.join(lines)+'\n').encode());build=[];runs=[];executables={};state={}
    def execute(label,command,env,marker,group):
        try:r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=90);data=r.stdout;code=r.returncode
        except subprocess.TimeoutExpired as e:data=e.stdout or b'';code=-999
        log=a.output/(label+'.log');log.write_bytes(data);row=dict(label=label,command=command,returncode=code,passed=code==0 and marker in data,log=log.name,logSha256=sha(log));group.append(row)
        save(a.output/'progress.json',dict(build=build,runs=runs));assert row['passed'],label
    for compiler in (('gcc','msvc') if a.compiler=='both' else (a.compiler,)):
        env=vc_environment() if compiler=='msvc' else dict(os.environ);directory=a.output/('build-'+compiler)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        flags=['-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl'] if compiler=='msvc' else ['-DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-DCMAKE_CXX_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe']
        execute('configure-'+compiler,['cmake','-S',str(project),'-B',str(directory),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',*flags],env,b'',build)
        execute('build-'+compiler,['cmake','--build',str(directory),'--parallel','2'],env,b'',build)
        exe=directory/'idle.exe';executables[str(exe)]=sha(exe);state[compiler]=dict(compileCommandsSha256=sha(directory/'compile_commands.json'),buildNinjaSha256=sha(directory/'build.ninja'),objects={str(p):sha(p) for p in directory.rglob('*') if p.suffix in ('.obj','.o')})
        env=dict(env);env['LASECSIMUL_LQEMU_CLOCK']='rational'
        env['LASECSIMUL_LQEMU_IDLE_HORIZON']='1'
        env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']='0'
        env.pop('LASECSIMUL_TEST_PLANNED_IDLE',None)
        if a.planned:env['LASECSIMUL_TEST_PLANNED_IDLE']='1'
        for chip,descriptor in (('integer',a.descriptor),('fractional',a.fractional_descriptor)):
            for factor in (('0',) if a.smoke else ('1','1.5','2','2.5','3','0')):
                for mode in a.modes or ('systick','peer-systick','external','peer-external','cancel','timer-cancel'):
                    execute('idle-'+compiler+'-'+chip+'-'+factor+'-'+mode,[str(exe),str(a.provider.resolve()),str(descriptor.resolve()),factor,mode],env,b'SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1',runs)
    for source,digest in {**inputs,**external}.items():assert sha(source)==digest,source
    save(a.output/'report.json',dict(passed=True,smoke=a.smoke,planned=a.planned,build=build,runs=runs,buildState=state,executables=executables,epochSha256=sha(a.output/'epoch.json'),cmakeSourceSha256=sha(project/'CMakeLists.txt'),providerSha256=sha(a.provider),scope='Real Core/native two-core WFI, idle accounting, native SysTick firmware and NVIC external IRQ, cancellation/reuse. No hardware cycle accuracy, complete producer migration, app circuit, independent clocks/new hardware/full R01/R04 acceptance.'))
    print(json.dumps(dict(passed=True,smoke=a.smoke,runs=len(runs),output=str(a.output))))
if __name__=='__main__':main()
