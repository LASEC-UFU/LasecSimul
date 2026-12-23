"""Native SysTick WFI traces at integer/fractional clocks, both Core compilers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess
from pathlib import Path
from test_service_scheduler import ROOT,SOURCES,INCLUDES,closure,vc_environment,sha,save

def main():
    if not __debug__:raise SystemExit('Native idle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('provider','descriptor','fractional','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--jobs',type=int,default=8)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False);inputs=closure()
    test=ROOT/'engine/tests/core_idle_systick.cpp';firmware=ROOT/'engine/tests/fixtures/st_idle_systick.S'
    inputs.update({str(path.resolve()):sha(path) for path in (test,firmware,Path(__file__).resolve(),a.provider,a.descriptor,a.fractional)})
    save(a.output/'inputs.json',inputs);snapshots=a.output/'sources';snapshots.mkdir()
    for name in inputs:
        path=Path(name)
        if ROOT in path.parents:
            dest=snapshots/(path.relative_to(ROOT).as_posix()+'.txt');dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(path.read_bytes())
    project=a.output/'project';project.mkdir();sources=[*[ROOT/name for name in SOURCES],ROOT/'core/src/simulation/Scheduler.cpp',test]
    lines=['cmake_minimum_required(VERSION 3.20)','project(NativeIdle LANGUAGES C CXX)','set(CMAKE_C_STANDARD 11)','set(CMAKE_CXX_STANDARD 20)',
           'if(MSVC)','add_compile_options(/EHsc)','endif()',
           'add_executable(native_idle '+' '.join('"'+p.as_posix()+'"' for p in sources)+')',
           'target_include_directories(native_idle PRIVATE '+' '.join('"'+p.as_posix()+'"' for p in INCLUDES)+')',
           'if(MINGW)','target_link_options(native_idle PRIVATE -municode)','endif()']
    (project/'CMakeLists.txt').write_text('\n'.join(lines)+'\n',encoding='utf-8');commands=[];traces={};cases=[]
    def run(cmd,name,env):
        commands.append(dict(name=name,command=cmd,idleHorizon=env.get('LASECSIMUL_LQEMU_IDLE_HORIZON'),skipEmptyPump=env.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP','0')));save(a.output/'commands.json',commands)
        with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=120)
        commands[-1]['returncode']=r.returncode;save(a.output/'commands.json',commands);assert not r.returncode,name
        return (a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
    base=dict(os.environ);base['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+base['PATH']
    for hz in (16000000,12000000):
        elf=a.output/f'systick-{hz}.elf';binary=a.output/f'systick-{hz}.bin';arm='C:/SourceCode/tools/msys64/ucrt64/bin/arm-none-eabi-'
        run([arm+'gcc.exe','-x','assembler-with-cpp','-mcpu=cortex-m4','-mthumb','-nostdlib','-Wl,-Ttext=0','-Wl,-e,reset','-Wl,--build-id=none','-DCPU_HZ='+str(hz),str(firmware),'-o',str(elf)],'firmware-'+str(hz),base)
        run([arm+'objcopy.exe','-O','binary',str(elf),str(binary)],'binary-'+str(hz),base)
    for compiler in ('gcc','msvc'):
        env=vc_environment() if compiler=='msvc' else dict(base);env['PATH']='C:/Program Files/CMake/bin;'+env['PATH'];build=a.output/('build-'+compiler)
        flags=['-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl'] if compiler=='msvc' else ['-DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe','-DCMAKE_CXX_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe']
        run(['cmake','-S',str(project),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',*flags],'configure-'+compiler,env)
        assert a.jobs>0
        run(['cmake','--build',str(build),'-j',str(a.jobs)],'build-'+compiler,env);env['LASECSIMUL_LQEMU_CLOCK']='rational'
        for hz,descriptor in ((16000000,a.descriptor),(12000000,a.fractional)):
            for mode in ('1','0'):
                env['LASECSIMUL_LQEMU_IDLE_HORIZON']=mode
                for origin in (('0','123456789') if mode=='1' else ('0',)):
                    for factor in (('1','1.5','2','2.5','3','0') if mode=='1' else ('0',)):
                        name=f'{compiler}-{hz}-{mode}-{origin}-{factor}'
                        text=run([str(build/'native_idle.exe'),str(a.provider),str(descriptor),str(a.output/f'systick-{hz}.bin'),factor,origin],name,env)
                        assert 'irq=199 systick=100k model=fp32-ns cleanup=joined' in text and 'quarantined' not in text and 'cleanup failed' not in text,name
                        trace=next(line for line in text.splitlines() if line.startswith('nativeIdleEdges='))
                        if hz in traces:assert traces[hz]==trace,name
                        else:traces[hz]=trace
                        cases.append(name)
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,cases=cases,providerSha256=sha(a.provider),tracesEqual=True,nativeSysTickHz=100000,
         profiles=[16000000,12000000],compilers=['gcc','msvc']))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
