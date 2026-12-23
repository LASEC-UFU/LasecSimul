"""Reject AVR adapter semantic defects using the accepted complete Core graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline',type=Path,required=True);parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--eigen',type=Path,required=True);parser.add_argument('--json',type=Path,required=True)
    a=parser.parse_args();base=a.baseline.resolve();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    report=json.loads((base/'report.json').read_text(encoding='utf-8'));assert report['passed'] and report['compiler']=='msvc'
    for section in ('inputs','external','artifacts','tools','protected'):
        for path,digest in report[section].items():assert sha(path)==digest,path
    source=ROOT/'core/src/mcu/lqemu/CheckedAvrGpioAdapter.cpp';text=source.read_text(encoding='utf-8')
    objects=sorted((base/'build/CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'));assert len(objects)>50
    archive=base/'build/lqemu_checked_host.lib';assert archive.is_file()
    bindings={str(p):sha(p) for p in [source,archive,base/'report.json',Path(__file__).resolve(),*objects]}
    variants={
        'latch-instead-of-pad':('return at==memStart()?s.pads[m_port]&s.gpio.mask[m_port]:value;','return value;','!(pin(10)&32)'),
        'future-candidate':('if((s.pending[p]&(1u<<b)) && s.stamped[p][b]<=ns){','if(s.pending[p]&(1u<<b)){','!(pin(30)&1)')}
    project=out/'project';project.mkdir();cmake=['cmake_minimum_required(VERSION 3.20)','project(avr_controls CXX)','set(CMAKE_CXX_STANDARD 20)']
    quote=lambda p:'"'+Path(p).resolve().as_posix()+'"'
    for label,(before,after,expected) in variants.items():
        assert text.count(before)==1,label
        variant=out/(label+'.cpp');variant.write_text(text.replace(before,after),encoding='utf-8');bindings[str(variant)]=sha(variant)
        cmake += ['add_executable('+label+' '+quote(variant)+' '+quote(ROOT/'core/test/core/mcu/CheckedAvrGpioTest.cpp')+' '+' '.join(quote(p) for p in objects)+')',
            'target_include_directories('+label+' PRIVATE '+' '.join(quote(p) for p in (ROOT/'core/src',ROOT/'core/src/mcu/lqemu',ROOT/'core/include',ROOT/'engine/cpu/include',ROOT/'engine/core/include',ROOT/'engine/chips/include',ROOT/'engine/cpu/avr',a.eigen,a.json/'include'))+')',
            'target_link_libraries('+label+' PRIVATE '+quote(archive)+')']
    (project/'CMakeLists.txt').write_text('\n'.join(cmake)+'\n',encoding='utf-8')
    env=vc_environment();env['PATH']='C:/Program Files/CMake/bin;'+env['PATH'];cc=shutil.which('cl',path=env['PATH']);commands=[]
    def run(label,cmd,expected=0):
        cmd=list(cmd);cmd[0]=shutil.which(cmd[0],path=env['PATH']) or cmd[0]
        with (out/(label+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=label,command=cmd,returncode=r.returncode,expected=expected));save(out/'commands.json',commands);assert r.returncode==expected,label
    build=out/'build';run('configure',['cmake','-S',str(project),'-B',str(build),'-G','Ninja','-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_COMPILER='+cc])
    run('build',['cmake','--build',str(build),'--parallel','2'])
    # The DLL path is valid, but both defects must fail in module_contract,
    # before native loading, not on an unrelated launch or missing resource.
    provider=next(Path(p) for p in report['external'] if p.endswith('build-msvc\\engine\\lqemu-cpu-avr.dll'))
    artifacts={}
    for label,(_,_,expected) in variants.items():
        exe=build/(label+'.exe');run(label,[str(exe),str(provider),str(base/'atmega328p.lqchip'),str(base/'atmega328p.elf'),'0','0'],1)
        assert expected in (out/(label+'.log')).read_text(encoding='utf-8'),label
        artifacts[str(exe)]=sha(exe)
    for path,digest in bindings.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,baseline=str(base),baselineManifestSha256=sha(base/'report.json'),
        inputs=bindings,artifacts=artifacts,commands=commands,controls=2,originalCoreObjectsUnchanged=True))
    print(json.dumps(dict(passed=True,output=str(out),controls=2)))

if __name__=='__main__':main()
