"""Build a private notification VPI and verify arena behavior with GCC/MSVC.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    env=dict(os.environ)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    cc=Path(shutil.which('gcc',path=env['PATH']));ghdl=Path(shutil.which('ghdl',path=env['PATH']))
    vpi=ROOT/'fpga/ghdl-vpi/lasecsimul_vpi.c'
    bridge=ROOT/'core/src/fpga/GhdlArenaBridge.cpp'
    test=ROOT/'core/test/core/fpga/GhdlArenaBridgeTest.cpp'
    files=[vpi,bridge,test,ROOT/'core/src/fpga/GhdlArenaBridge.hpp',ROOT/'core/src/fpga/GhdlArenaTypes.hpp',
        ROOT/'core/include/lasecsimul/fpga_arena_abi.h',ROOT/'core/include/lasecsimul/LogicValue.hpp',
        Path(__file__).resolve(),Path(__file__).with_name('test_service_api.py')]
    inputs={str(f):sha(f) for f in files};artifacts={};commands=[]
    source=out/'source';source.mkdir()
    for f in files:shutil.copy2(f,source/f.name)

    def run(name,command,current=env):
        command=list(map(str,command))
        with (out/(name+'.log')).open('wb') as stream:
            r=subprocess.run(command,cwd=ROOT,env=current,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,returncode=r.returncode,log=name+'.log',logSha256=sha(out/(name+'.log'))))
        save(out/'commands.json',commands)
        text=(out/(name+'.log')).read_text(encoding='utf-8',errors='replace')
        assert r.returncode==0,(name,text[-3000:])
        return text

    cflags=run('ghdl-cflags',[ghdl,'--vpi-cflags']).strip()
    ldflags=run('ghdl-ldflags',[ghdl,'--vpi-ldflags']).strip()
    library=Path(run('ghdl-library-dir',[ghdl,'--vpi-library-dir']).strip())/'libghdlvpi.dll'
    inputs.update({str(f):sha(f) for f in (cc,ghdl,library)})
    dll=out/'lasecsimul_vpi.dll'
    run('build-vpi',[cc,*shlex.split(cflags,posix=False),'-I',ROOT/'core/include','-Wall','-O2','-static-libgcc','-o',dll,vpi,*shlex.split(ldflags,posix=False)])
    raw=dll.read_bytes().lower()
    assert all(n not in raw for n in (b'libwinpthread-1.dll',b'libstdc++-6.dll',b'libgcc_s_seh-1.dll'))
    shutil.copy2(library,out/library.name)
    artifacts[str(dll)]=sha(dll);artifacts[str(out/library.name)]=sha(out/library.name)
    for compiler in ('gcc','msvc'):
        exe=out/(compiler+'-arena.exe')
        if compiler=='gcc':
            tool=cc.with_name('g++.exe');current=env
            cmd=[tool,'-std=c++20','-O2','-I'+str(ROOT/'core/include'),'-I'+str(ROOT/'core/src'),bridge,test,'-o',exe]
        else:
            current=vc_environment();tool=Path(shutil.which('cl',path=current['PATH']))
            cmd=[tool,'/nologo','/std:c++20','/EHsc','/O2','/MD','/showIncludes','/I'+str(ROOT/'core/include'),
                '/I'+str(ROOT/'core/src'),bridge,test,'/Fo'+str(out)+'/', '/Fe'+str(exe)]
        inputs[str(tool)]=sha(tool)
        log=run('build-'+compiler,cmd,current)
        if compiler=='msvc':
            for line in log.splitlines():
                m=re.match(r'Note: including file:\s+(.*)',line)
                if m:inputs[str(Path(m[1].strip()).resolve())]=sha(m[1].strip())
        log=run('test-'+compiler,[exe],current)
        assert 'reject stale wakes' in log and 'unavailable event pair preserves' in log and 'Todos os testes passaram.' in log
        artifacts[str(exe)]=sha(exe)
    for name,h in {**inputs,**artifacts}.items():assert sha(name)==h,name
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,vpi=str(dll),vpiSha256=sha(dll),
        arenaCompilers=['gcc','msvc'],compilerJobs=1,testsSequential=True,productionVpiOverwritten=False))
    print(json.dumps(dict(passed=True,vpi=str(dll))))


if __name__=='__main__':main()
