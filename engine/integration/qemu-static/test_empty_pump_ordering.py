"""Compare checked CPU observer/cancellation ordering with empty-pump elision.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess
from pathlib import Path
from test_service_scheduler import ROOT,SOURCES,INCLUDES,closure,vc_environment,sha,save

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('provider','descriptor','fractional','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--compiler',choices=('gcc','msvc','both'),default='both')
    p.add_argument('--smoke',action='store_true');p.add_argument('--jobs',type=int,default=2)
    a=p.parse_args();assert a.jobs>0;a.output=a.output.resolve();a.output.mkdir(parents=True,exist_ok=False)
    test=ROOT/'engine/tests/core_empty_pump.cpp';inputs=closure()
    inputs.update({str(f.resolve()):sha(f) for f in (test,Path(__file__).resolve(),a.provider,a.descriptor,a.fractional)})
    save(a.output/'inputs.json',inputs);commands=[];cases=[];mismatches=[];binaries={}
    def run(cmd,name,env):
        row=dict(name=name,command=cmd,skipEmptyPump=env.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP'),returncode=None)
        commands.append(row);save(a.output/'commands.json',commands)
        with (a.output/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=120)
        row['returncode']=r.returncode;save(a.output/'commands.json',commands);assert not r.returncode,name
        return (a.output/(name+'.log')).read_text(errors='replace')
    project=a.output/'project';project.mkdir()
    sources=[*[ROOT/n for n in SOURCES],ROOT/'core/src/simulation/Scheduler.cpp',test]
    (project/'CMakeLists.txt').write_text('\n'.join(['cmake_minimum_required(VERSION 3.20)','project(EmptyPump LANGUAGES C CXX)',
        'set(CMAKE_C_STANDARD 11)','set(CMAKE_CXX_STANDARD 20)','if(MSVC)','add_compile_options(/EHsc)','endif()',
        'add_executable(ordering '+' '.join('"'+f.as_posix()+'"' for f in sources)+')',
        'target_include_directories(ordering PRIVATE '+' '.join('"'+f.as_posix()+'"' for f in INCLUDES)+')',
        'if(MINGW)','target_link_options(ordering PRIVATE -municode)','endif()'])+'\n',encoding='utf-8',newline='\n')
    for compiler in (('gcc','msvc') if a.compiler=='both' else (a.compiler,)):
        env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        build=a.output/('build-'+compiler)
        flags=['-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl'] if compiler=='msvc' else [
            '-DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-DCMAKE_CXX_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe']
        run(['cmake','-S',str(project),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',*flags],'configure-'+compiler,env)
        run(['cmake','--build',str(build),'-j',str(a.jobs)],'build-'+compiler,env)
        binary=build/'ordering.exe';binaries[compiler]=sha(binary)
        env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1')
        for hz,desc in ((16000000,a.descriptor),) if a.smoke else ((16000000,a.descriptor),(12000000,a.fractional)):
            for origin in ('0',) if a.smoke else ('0','123456789'):
                for factor in ('0',) if a.smoke else ('1','1.5','2','2.5','3','0'):
                    for mode,settled in [('observer','1'),('observer','0'),('progress-stop','0'),('queued-stop','0')]:
                        key=f'{compiler}-{hz}-{origin}-{factor}-{mode}-{settled}';traces=[]
                        for skip in ('0','1'):
                            env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']=skip
                            text=run([str(binary),str(a.provider),str(desc),factor,origin,mode,settled],key+'-'+skip,env)
                            traces.append(next(s for s in text.splitlines() if s.startswith('emptyPumpTrace=')))
                        cases.append(key)
                        if traces[0]!=traces[1]:mismatches.append(dict(case=key,traces=traces))
    for f,h in inputs.items():assert sha(f)==h,f
    save(a.output/'report.json',dict(passed=not mismatches,cases=cases,mismatches=mismatches,inputs=inputs,binaries=binaries,sameBinary=True,smoke=a.smoke))
    print(json.dumps(dict(output=str(a.output),cases=len(cases),mismatches=len(mismatches))))
    if mismatches:raise SystemExit(1)
if __name__=='__main__':main()
