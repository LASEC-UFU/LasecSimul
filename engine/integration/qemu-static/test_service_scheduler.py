"""Build actual Core Scheduler/service hosts; verify two-MCU causal traces.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,subprocess,sys
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

SOURCES=['core/src/mcu/lqemu/'+n for n in ('CheckedCpuSession.cpp','CheckedCpuService.cpp','CheckedCpuScheduler.cpp')]+['engine/core/src/time.c','engine/chips/src/chip.c','engine/chips/src/chip_cpu.c']
TESTS={'cohort':'CheckedCpuServiceSchedulerTest.cpp','driver':'CheckedCpuDriverTest.cpp','scheduler':'CheckedCpuSchedulerTest.cpp'}
INCLUDES=[ROOT/p for p in ('core/include','core/src','engine/cpu/include','engine/core/include','engine/chips/include')]

def closure():
    pending=[ROOT/p for p in SOURCES]+[ROOT/'core/src/simulation/Scheduler.cpp']+[ROOT/'core/test/core/mcu'/p for p in TESTS.values()]+[ROOT/'core/CMakeLists.txt',Path(__file__).resolve()];result={}
    while pending:
        path=pending.pop().resolve()
        if str(path) in result:continue
        result[str(path)]=sha(path)
        if path.suffix=='.py':
            for name in re.findall(r'^from\s+(\w+)\s+import',path.read_text(encoding='utf-8'),re.M):
                candidate=path.parent/(name+'.py')
                if candidate.is_file():pending.append(candidate)
            continue
        if path.suffix not in ('.c','.cpp','.h','.hpp'):continue
        for name in re.findall(r'^\s*#include\s+"([^"]+)"',path.read_text(encoding='utf-8'),re.M):
            choices=[path.parent/name,*[d/name for d in INCLUDES]];found=next((p.resolve() for p in choices if p.is_file()),None)
            if found:pending.append(found)
            else:raise ValueError(('unresolved own include',path,name))
    return result

def main():
    if not __debug__:raise SystemExit('Service Scheduler verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider','old-service','descriptor','fractional-descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--compiler',choices=('gcc','msvc','both'),default='both');p.add_argument('--smoke',action='store_true')
    p.add_argument('--modes',nargs='+',choices=('normal','cancel','read-throw','commit-throw','idle-refused'))
    p.add_argument('--control',choices=('none','drop-origin','future-grant'),default='none');a=p.parse_args()
    if a.control!='none' and not a.smoke:raise ValueError('negative controls require --smoke')
    a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False);inputs=closure();snapshots=a.output/'own-sources';snapshots.mkdir()
    for path in inputs:
        dest=snapshots/(Path(path).relative_to(ROOT).as_posix()+'.txt');dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(Path(path).read_bytes())
    external={str(p.resolve()):sha(p) for p in (a.provider,a.old_service,a.descriptor,a.fractional_descriptor)}
    save(a.output/'epoch.json',dict(inputs=inputs,external=external,smoke=a.smoke,control=a.control))
    project=a.output/'project';project.mkdir();lines=['cmake_minimum_required(VERSION 3.20)','project(ServiceScheduler LANGUAGES C CXX)','set(CMAKE_C_STANDARD 11)','set(CMAKE_CXX_STANDARD 20)','if(MSVC)','add_compile_options(/EHsc)','endif()']
    sources=[ROOT/n for n in SOURCES]
    if a.control!='none':
        original=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp';text=original.read_text(encoding='utf-8')
        anchor,replacement={
            'drop-origin':('epoch->offsetPs=static_cast<LqTime>(epoch->originNs*1000)-epoch->initial[0].global.now_ps;','epoch->offsetPs=0;'),
            'future-grant':('m_maximum(1),m_continuous(true)','m_maximum(1),m_continuous(false)'),
        }[a.control]
        assert text.count(anchor)==1;target=project/'CheckedCpuScheduler-control.cpp';target.write_bytes(text.replace(anchor,replacement).encode());sources[sources.index(original)]=target
        (snapshots/'control.cpp.txt').write_bytes(target.read_bytes())
    lines+=['add_library(host STATIC '+' '.join('"'+p.as_posix()+'"' for p in sources)+')','target_include_directories(host PUBLIC '+' '.join('"'+p.as_posix()+'"' for p in INCLUDES)+')','target_include_directories(host PRIVATE "'+(ROOT/'core/src/mcu/lqemu').as_posix()+'")','add_library(runtime STATIC "'+(ROOT/'core/src/simulation/Scheduler.cpp').as_posix()+'")','target_include_directories(runtime PUBLIC '+' '.join('"'+p.as_posix()+'"' for p in INCLUDES)+')']
    for target,name in TESTS.items():lines+=['add_executable('+target+' "'+(ROOT/'core/test/core/mcu'/name).as_posix()+'")','target_link_libraries('+target+' PRIVATE host runtime)','if(MINGW)','target_link_options('+target+' PRIVATE -municode)','endif()']
    (project/'CMakeLists.txt').write_bytes(('\n'.join(lines)+'\n').encode());runs=[];build=[];executables={};build_state={}
    def execute(label,command,env,marker,group):
        try:r=subprocess.run(command,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=90);data=r.stdout;code=r.returncode
        except subprocess.TimeoutExpired as e:data=e.stdout or b'';code=-999
        log=a.output/(label+'.log');log.write_bytes(data);row=dict(label=label,command=command,returncode=code,passed=code==0 and marker in data,log=log.name,logSha256=sha(log));group.append(row)
        rejected=a.control!='none' and group is runs and code==1 and b'line ' in data and (b'CPU_ERROR:' in data or b'trace==' in data)
        row['expectedRejection']=rejected
        save(a.output/'progress.json',dict(build=build,runs=runs));assert row['passed'] or rejected,label
    compilers=('gcc','msvc') if a.compiler=='both' else (a.compiler,)
    for compiler in compilers:
        env=vc_environment() if compiler=='msvc' else dict(os.environ);directory=a.output/('build-'+compiler)
        flags=['-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl'] if compiler=='msvc' else ['-DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-DCMAKE_CXX_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe']
        execute('configure-'+compiler,['cmake','-S',str(project),'-B',str(directory),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',*flags],env,b'',build)
        execute('build-'+compiler,['cmake','--build',str(directory),'-j','8'],env,b'',build)
        for target in TESTS:executables[str(directory/(target+'.exe'))]=sha(directory/(target+'.exe'))
        build_state[compiler]=dict(compileCommandsSha256=sha(directory/'compile_commands.json'),buildNinjaSha256=sha(directory/'build.ninja'),objects={str(p):sha(p) for p in directory.rglob('*') if p.suffix in ('.obj','.o')})
        env=dict(env);env['LASECSIMUL_LQEMU_CLOCK']='rational'
        factors=('0',) if a.smoke else ('1','1.5','2','2.5','3','0')
        modes=a.modes or (('normal',) if a.smoke else ('normal','cancel','read-throw','commit-throw','idle-refused'))
        for chip,descriptor in (('integer',a.descriptor),('fractional',a.fractional_descriptor)):
            for factor in factors:
                for mode in modes:execute('cohort-'+compiler+'-'+chip+'-'+factor+'-'+mode,[str(directory/'cohort.exe'),str(a.provider.resolve()),str(descriptor.resolve()),factor,mode],env,b'SERVICE_SCHEDULER cohorts=3 sessions=6 busyEpochRefused=3 lateStartRefused=3 mappingsReleased=1 terminalClosed=1',runs)
        if not a.smoke:
            for clock in ('legacy','rational'):
                env['LASECSIMUL_LQEMU_CLOCK']=clock
                for factor in factors:
                    for mode in ('normal','throws'):
                        command=[str(directory/'scheduler.exe'),str(a.provider.resolve()),str(a.descriptor.resolve()),factor]+(['throws'] if mode=='throws' else [])
                        execute('scheduler-'+compiler+'-'+clock+'-'+factor+'-'+mode,command,env,b'Core checked CPU: worker=1 closed=1',runs)
                    for mode in ('normal','boundary','small','cancel','read-throw','write-throw','commit-throw'):
                        execute('driver-'+compiler+'-'+clock+'-'+factor+'-'+mode,[str(directory/'driver.exe'),str(a.provider.resolve()),str(a.descriptor.resolve()),factor,mode],env,b'Core automatic grants:',runs)
            env['LASECSIMUL_LQEMU_CLOCK']='legacy';execute('epoch-legacy-refused-'+compiler,[str(directory/'cohort.exe'),str(a.provider.resolve()),str(a.descriptor.resolve()),'0','epoch-refused'],env,b'SERVICE_EPOCH refused=1 terminalClosed=1',runs)
            env['LASECSIMUL_LQEMU_CLOCK']='rational';execute('epoch-absent-refused-'+compiler,[str(directory/'cohort.exe'),str(a.old_service.resolve()),str(a.descriptor.resolve()),'0','epoch-refused'],env,b'SERVICE_EPOCH refused=1 terminalClosed=1',runs)
    for path,digest in {**inputs,**external}.items():assert sha(path)==digest,path
    detected=a.control!='none' and all(r['expectedRejection'] for r in runs)
    save(a.output/'report.json',dict(passed=a.control=='none',control=a.control,controlDetected=detected,smoke=a.smoke,build=build,buildState=build_state,cmakeSourceSha256=sha(project/'CMakeLists.txt'),runs=runs,executables=executables,epochSha256=sha(a.output/'epoch.json'),providerSha256=sha(a.provider),nativeProviderReused=True,scope='Real Core Scheduler with shared native service epochs, two MCU board callbacks and repeated cohorts; selected modes and legacy driver regression. Idle/timers require the dedicated campaign; no integrated app circuit, clocks/DMA/new hardware/full R01/R04 acceptance.'))
    print(json.dumps(dict(passed=a.control=='none',control=a.control,controlDetected=detected,smoke=a.smoke,runs=len(runs),output=str(a.output))))
if __name__=='__main__':main()
