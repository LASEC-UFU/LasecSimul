"""Clock Stop/Start with a retained real SimulationSession plan.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, json, shutil, subprocess
from pathlib import Path
from test_service_api import ROOT, save, sha, vc_environment

SOURCE = r'''
#include "components/sources/Clock.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include "session/SimulationSession.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace lasecsimul;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while(0)
int main(){try{
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);
    components::Clock* clock=nullptr;
    session.components().registerFactory("test.clock",[&](const registry::ComponentParams&){
        auto p=std::make_unique<components::Clock>(session.scheduler(),Pin{"out"},5,1000,true);
        clock=p.get();return p;
    });
    const auto index=session.addComponent("test.clock",{});
    auto level=[&]{uint8_t state=99;CHECK(clock->getState(&state,1)==1);return state!=0;};
    const auto plan=session.simulationPlan();uint64_t previous=0;
    for(unsigned epoch=0;epoch<20;++epoch){
        CHECK(session.scheduler().nowNs()==0);const bool old=level();
        session.scheduler().runUntil(250000);
        const auto execution=session.activeExecutionId();CHECK(execution && execution!=previous);
        previous=execution;session.beginExecutionIfNeeded();session.beginExecutionIfNeeded();
        CHECK(session.activeExecutionId()==execution && session.simulationPlan()==plan);
        session.scheduler().runUntil(499999);CHECK(level()==old);
        CHECK(std::abs(session.nodeVoltageOfPin(index,"out")-(old?5:0))<1e-6);
        session.scheduler().runUntil(500000);CHECK(level()!=old);
        CHECK(std::abs(session.nodeVoltageOfPin(index,"out")-(old?0:5))<1e-6);
        session.scheduler().runUntil(600000);CHECK(level()!=old);
        session.stopSimulation();CHECK(session.scheduler().pendingEventCount()==0);
        CHECK(!session.activeExecutionId() && session.simulationPlan()==plan && level()!=old);
    }
    session.shutdown();
    std::cout<<"ClockSessionRestart epochs=20 cachedPlan=1 exactEdge=500000 voltage=1 retainedState=1\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
'''


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--core-manifest',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    core=json.loads(a.core_manifest.read_text());assert core['passed']
    def verify():
        for group in ['inputs','external','protected','tools','artifacts']:
            for f,h in core[group].items():assert sha(f)==h,f
    verify();build=Path(core['build'])
    objects=sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'));assert len(objects)==80
    archive=build/'lqemu_checked_host.lib';env=vc_environment()
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    for key in list(env):
        if key.startswith('LASECSIMUL_TEST_'):env.pop(key)
    cc=Path(shutil.which('cl',path=env['PATH']))
    inputs={str(f.resolve()):sha(f) for f in [a.core_manifest,Path(__file__),archive,cc,*objects]}
    save(out/'inputs.json',inputs);project=out/'project';project.mkdir()
    source=project/'client.cpp';source.write_bytes(SOURCE.encode());q=lambda f:'"'+f.resolve().as_posix()+'"'
    includes=[ROOT/f for f in ['core/src','core/include','engine/cpu/include','engine/core/include','engine/chips/include','core/build/_deps/eigen-src','core/build/_deps/nlohmann_json-src/include']]
    cmake='\n'.join(['cmake_minimum_required(VERSION 3.20)','project(ClockSession CXX)','set(CMAKE_CXX_STANDARD 20)',
        'add_executable(client '+' '.join(q(f) for f in [source,*objects])+')',
        'target_compile_options(client PRIVATE /EHsc)','target_compile_definitions(client PRIVATE NOMINMAX)',
        'target_include_directories(client PRIVATE '+' '.join(map(q,includes))+')',
        'target_link_libraries(client PRIVATE '+q(archive)+')'])+'\n'
    (project/'CMakeLists.txt').write_bytes(cmake.encode());commands=[]
    for name,cmd in [('configure',['cmake','-S',project,'-B',out/'build','-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_COMPILER='+str(cc)]),
                     ('build',['cmake','--build',out/'build','--parallel','2']),('run',[out/'build/client.exe'])]:
        cmd=list(map(str,cmd))
        with (out/(name+'.log')).open('wb') as log:
            r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=180 if name!='run' else 30)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode));save(out/'commands.json',commands)
        assert r.returncode==0,name
    assert 'ClockSessionRestart epochs=20 cachedPlan=1 exactEdge=500000' in (out/'run.log').read_text()
    verify()
    for f,h in inputs.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,epochs=20,coreObjectsReused=80,
        artifacts={str(source):sha(source),str(out/'build/client.exe'):sha(out/'build/client.exe')}))
    print(json.dumps(dict(passed=True,output=str(out),epochs=20)))

if __name__=='__main__':main()
