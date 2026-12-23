"""Private sampled phase instrumentation; never patches installed/product sources.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,re,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

HEADER=r'''
#pragma once
#include <chrono>
#include <cstdio>
namespace irq_profile {
struct Slot { unsigned long long calls=0,samples=0,ns=0; };
inline const char* names[]={"pump","run","idle","queryIdle","cycles","account","beforeRun","afterIo","acceptedInputs"};
struct Data { Slot slots[9]; ~Data(){
 std::fprintf(stderr,"checkedPhaseProfile={");
 for(unsigned i=0;i<9;++i){auto s=slots[i];std::fprintf(stderr,"%s\"%s\":{\"calls\":%llu,\"samples\":%llu,\"sampleNs\":%llu}",i?",":"",names[i],s.calls,s.samples,s.ns);}
 std::fprintf(stderr,"}\n");
}};
inline thread_local Data data;
struct Scope {
 Slot& slot; bool sample; std::chrono::steady_clock::time_point start;
 explicit Scope(unsigned i):slot(data.slots[i]),sample((++slot.calls%64)==1){if(sample)start=std::chrono::steady_clock::now();}
 ~Scope(){if(sample){slot.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();++slot.samples;}}
};
}
'''

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('core_manifest','built','output'):p.add_argument('--'+n.replace('_','-'),type=Path,required=True)
    p.add_argument('--stride',type=int,default=67,help='Sampling interval; choose coprime to the observed workload period')
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    assert 2<=a.stride<=4096
    core=json.loads(a.core_manifest.read_text());bench=json.loads((a.built/'report.json').read_text());assert core['passed'] and bench['passed']
    for group in ('inputs','external','artifacts','tools','protected'):
        for f,h in core[group].items():assert sha(f)==h,f
    build=Path(core['build']);objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'));assert len(objects)>50
    archive=build/'lqemu_checked_host.lib';test=ROOT/'engine/tests/core_checked_irq_bench.cpp'
    inputs={str(f.resolve()):sha(f) for f in [a.core_manifest,a.built/'report.json',archive,test,Path(__file__),*objects]}
    header=out/'phase.hpp';header.write_text(HEADER.replace('slot.calls%64','slot.calls%'+str(a.stride)),encoding='utf-8');generated=[header]
    specs={
      'CheckedCpuSession.cpp':[(r'int CheckedCpuSession::'+name+r'\([^\n]+\)\n\{',idx) for name,idx in [('run',1),('idle',2),('queryIdle',3),('cycles',4)]],
      'CheckedCpuScheduler.cpp':[(r'void CheckedCpuScheduler::pump\(\) noexcept\n\{',0),(r'void CheckedCpuScheduler::account\([^\n]+\)\n\{',5)],
      'McuComponentChecked.cpp':[(r'void afterIo\(uint64_t at\) \{',7),(r'void acceptInputs\(uint64_t at\) override \{',8),(r'\[this\]\(uint64_t at\)\{\n                if\(m_inputFailure\)',6)]}
    sources=[]
    for name,hooks in specs.items():
        source=ROOT/'core/src/mcu/lqemu'/name;inputs[str(source)]=sha(source);text=source.read_text(encoding='utf-8')
        for pattern,index in hooks:
            matches=list(re.finditer(pattern,text));assert len(matches)==1,(name,pattern)
            m=matches[0]
            pos=m.end() if index!=6 else text.index('{',m.start())+1
            text=text[:pos]+' irq_profile::Scope phase_scope('+str(index)+'); '+text[pos:]
        dest=out/name;dest.write_text('#include "phase.hpp"\n'+text,encoding='utf-8');sources.append(dest);generated.append(dest)
    project=out/'project';project.mkdir();q=lambda f:'"'+Path(f).resolve().as_posix()+'"'
    includes=[ROOT/s for s in ['core/src','core/src/mcu/lqemu','core/include','engine/cpu/include','engine/core/include','engine/chips/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include']]
    cmake='\n'.join(['cmake_minimum_required(VERSION 3.20)','project(irq_profile CXX)','set(CMAKE_CXX_STANDARD 20)',
        'add_executable(profile '+ ' '.join(q(f) for f in [*sources,test,*objects])+')',
        'target_compile_definitions(profile PRIVATE NOMINMAX)',
        'target_include_directories(profile PRIVATE '+' '.join(map(q,includes))+')',
        'target_link_libraries(profile PRIVATE '+q(archive)+')'])+'\n'
    (project/'CMakeLists.txt').write_text(cmake,encoding='utf-8');generated.append(project/'CMakeLists.txt')
    env=vc_environment();env['PATH']='C:/Program Files/CMake/bin;'+env['PATH'];env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1');cc=shutil.which('cl',path=env['PATH']);commands=[]
    def run(name,cmd):
        cmd=list(map(str,cmd));cmd[0]=shutil.which(cmd[0],path=env['PATH']) or cmd[0]
        with (out/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode));save(out/'commands.json',commands);assert r.returncode==0,name
    dest=out/'build';run('configure',['cmake','-S',project,'-B',dest,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_COMPILER='+cc]);run('build',['cmake','--build',dest,'--parallel','2'])
    template=next(c['command'] for c in json.loads((a.built/'commands.json').read_text()) if c['name']=='measured-0-100000');template[0]=str(dest/'profile.exe')
    for f in template[1:4]:inputs[str(Path(f).resolve())]=sha(f)
    assert sha(template[1])==bench['providerSha256']
    assert sha(template[3])==bench['firmwareSha256'][Path(template[3]).name]
    results=[]
    for i in range(3):
        name='profile-'+str(i);run(name,template);lines=(out/(name+'.log')).read_text().splitlines()
        result=json.loads(next(s.split('=',1)[1] for s in lines if s.startswith('checkedIrqBench=')));assert result['passed'] and result['interrupts']==10000
        phases=[json.loads(s.split('=',1)[1]) for s in lines if s.startswith('checkedPhaseProfile=')];assert phases
        for label in ['pump','run','idle','queryIdle','cycles','account','beforeRun','afterIo']:
            assert sum(x[label]['calls'] for x in phases)>0,label
        results.append(dict(benchmark=result,phases=phases))
    for f,h in inputs.items():assert sha(f)==h,f
    inputs.update({str(f):sha(f) for f in generated});inputs[cc]=sha(cc)
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,results=results,sampleStride=a.stride,inclusivePhases=True,scope='entire owner lifetime including warmup; instrumented timings are not throughput benchmarks',artifacts={str(dest/'profile.exe'):sha(dest/'profile.exe')}))
    print(json.dumps(dict(passed=True,output=str(out))))
if __name__=='__main__':main()
