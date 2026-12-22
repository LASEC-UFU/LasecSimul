"""Cross-compiler idle snapshot, fractional phase and predicted native wake.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,shutil,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save,vc_environment

def main():
    if not __debug__:raise SystemExit('Query verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','old-library','descriptor','fractional','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    native=json.loads((a.native/'report.json').read_text(encoding='utf-8'));assert native['passed'] and native['full']
    library=Path(native['provider']);assert sha(library)==native['providerSha256']
    sources=[ROOT/name for name in ('engine/tests/cpu_idle_query_client.cpp','core/src/mcu/lqemu/CheckedCpuSession.cpp','core/src/mcu/lqemu/CheckedCpuService.cpp')]
    paths=[*sources,*[ROOT/name for name in ('core/src/mcu/lqemu/CheckedCpuSession.hpp','core/src/mcu/lqemu/CheckedCpuService.hpp')],
           *list((ROOT/'engine/cpu/include/lqemu').glob('*.h')),library,a.old_library,a.descriptor,a.fractional,Path(__file__).resolve()]
    inputs={str(path.resolve()):sha(path) for path in paths};save(a.output/'inputs.json',inputs)
    for path in sources+[Path(__file__).resolve()]:shutil.copyfile(path,a.output/(path.name+'.txt'))
    includes=[ROOT/name for name in ('core/src','core/include','engine/cpu/include')];cases=[]
    for compiler in ('gcc','msvc'):
        folder=a.output/compiler;folder.mkdir();exe=folder/'query.exe';env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        if compiler=='gcc':cmd=['C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe','-std=c++20','-O2','-static','-municode',*['-I'+str(path) for path in includes],*map(str,sources),'-o',str(exe)]
        else:cmd=[shutil.which('cl',path=env['PATH']),'/nologo','/std:c++20','/EHsc','/O2',*['/I'+str(path) for path in includes],*map(str,sources),'/Fe'+str(exe),'/Fo'+str(folder)+'/']
        save(folder/'build-command.json',cmd)
        with (folder/'build.log').open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT)
        assert not r.returncode,('build',compiler)
        for hz,descriptor in ((16000000,a.descriptor),(12000000,a.fractional)):
            for mode,provider in (('normal',library),('legacy',library),('missing',a.old_library)):
                env['LASECSIMUL_LQEMU_CLOCK']='legacy' if mode=='legacy' else 'rational';name=f'{compiler}-{hz}-{mode}'
                cmd=[str(exe),str(provider),str(descriptor),str(hz),mode]
                with (a.output/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=30)
                cases.append(dict(name=name,command=cmd,clock=env['LASECSIMUL_LQEMU_CLOCK'],returncode=r.returncode));save(a.output/'runs.json',cases)
                assert not r.returncode,name
                text=(a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
                assert ('readonly=16 predictedWake=exact foreign=refused' if mode=='normal' else 'unsupported=1 outputs=preserved closed=1') in text
                assert 'quarantined' not in text
    for name,digest in inputs.items():assert sha(name)==digest,name
    save(a.output/'report.json',dict(passed=True,cases=cases,providerSha256=sha(library),oldProviderSha256=sha(a.old_library),
         compilers=['gcc','msvc'],profiles=[16000000,12000000],fractionalPhaseVerified=True))
    print(json.dumps(dict(passed=True,output=str(a.output),cases=len(cases))))
if __name__=='__main__':main()
