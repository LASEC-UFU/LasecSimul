"""Single-core service clock transactions, epoch reset and refusal controls.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('library','old-library','descriptor','fractional','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    sources=[ROOT/name for name in ('engine/tests/cpu_service_clock_client.cpp','core/src/mcu/lqemu/CheckedCpuSession.cpp','core/src/mcu/lqemu/CheckedCpuService.cpp')]
    paths=[*sources,*list((ROOT/'engine/cpu/include/lqemu').glob('*.h')),
           *[ROOT/('core/src/mcu/lqemu/'+name) for name in ('CheckedCpuSession.hpp','CheckedCpuService.hpp')],a.library,a.old_library,a.descriptor,a.fractional,Path(__file__).resolve()]
    inputs={str(path.resolve()):sha(path) for path in paths};save(a.output/'inputs.json',inputs)
    for path in sources+[Path(__file__).resolve()]:shutil.copyfile(path,a.output/(path.name+'.txt'))
    cases=[]
    for compiler in ('gcc','msvc'):
        folder=a.output/compiler;folder.mkdir();exe=folder/'clock.exe';env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        includes=[ROOT/name for name in ('core/src','core/include','engine/cpu/include','engine/core/include')]
        if compiler=='gcc':cmd=['C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe','-std=c++20','-O2','-static','-municode',*['-I'+str(path) for path in includes],*map(str,sources),'-o',str(exe)]
        else:cmd=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2',*['/I'+str(path) for path in includes],*map(str,sources),'/Fe'+str(exe),'/Fo'+str(folder)+'/']
        save(folder/'build-command.json',cmd)
        with (folder/'build.log').open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT)
        assert not r.returncode,('build',compiler)
        for hz,descriptor in ((16000000,a.descriptor),(12000000,a.fractional)):
            for mode in ('normal','legacy','dual','missing','dual-required'):
                env['LASECSIMUL_LQEMU_CLOCK']='legacy' if mode=='legacy' else 'rational'
                cmd=[str(exe),str(a.old_library if mode=='missing' else a.library),str(descriptor),str(hz),mode]
                name=f'{compiler}-{hz}-{mode}';log=a.output/(name+'.log')
                with log.open('wb') as out:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=out,stderr=subprocess.STDOUT,timeout=40)
                cases.append(dict(name=name,command=cmd,returncode=r.returncode,logSha256=sha(log)));save(a.output/'runs.json',cases)
                assert not r.returncode,name
    for path,digest in inputs.items():assert sha(path)==digest,path
    save(a.output/'report.json',dict(passed=True,cases=cases,inputs=inputs,executables={str(a.output/compiler/'clock.exe'):sha(a.output/compiler/'clock.exe') for compiler in ('gcc','msvc')}))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
