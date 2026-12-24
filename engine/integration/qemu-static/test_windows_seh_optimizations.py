"""Verify the MinGW SEH frame under debug, optimized and LTO code generation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import os
from pathlib import Path
import subprocess
import time
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    paths=[ROOT/n for n in ('core/src/plugins/CrashGuard.hpp','core/src/plugins/CrashGuard.cpp',
        'core/src/platform/WindowsThreadHandle.hpp','core/test/core/plugins/CrashGuardWindowsTest.cpp',
        'engine/integration/qemu-static/test_windows_seh_optimizations.py','engine/integration/qemu-static/test_service_api.py')]
    inputs={str(f):sha(f) for f in paths}
    for f in paths:
        copy=out/'source'/f.relative_to(ROOT);copy.parent.mkdir(parents=True,exist_ok=True);copy.write_bytes(f.read_bytes())
    gcc=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe');inputs[str(gcc)]=sha(gcc)
    for name in ('include/excpt.h','include/pthread.h','bin/libwinpthread-1.dll'):
        f=gcc.parent.parent/name;inputs[str(f)]=sha(f)
    env=dict(os.environ);env['PATH']=str(gcc.parent)+';'+env['PATH'];commands=[];artifacts={}

    def run(name,cmd,expected=0):
        start=time.monotonic();cmd=list(map(str,cmd))
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=120)
        log=out/(name+'.log');commands.append(dict(name=name,command=cmd,returncode=r.returncode,expected=expected,
            seconds=time.monotonic()-start,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        assert (r.returncode & 0xffffffff)==expected,(name,log.read_text(errors='replace')[-5000:])
        return log.read_text(errors='replace')

    for name,flags in (('debug',['-O0']),('release',['-O3']),('lto',['-O3','-flto'])):
        exe=out/(name+'.exe')
        run(name+'-build',[gcc,'-std=c++20','-Wall','-Wextra','-Werror',*flags,'-I'+str(ROOT/'core/src'),
            ROOT/'core/test/core/plugins/CrashGuardWindowsTest.cpp',ROOT/'core/src/plugins/CrashGuard.cpp','-o',exe])
        text=run(name+'-test',[exe]);assert 'native-handle=exact' in text
        run(name+'-outside',[exe,'--outside'],0xc0000005);artifacts[str(exe)]=sha(exe)
    for group in (inputs,artifacts):
        for path,digest in group.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,variants=['debug','release','lto'],
        compilerJobs=1,testsSequential=True,fullAuditComplete=False))
    print('WINDOWS SEH optimization variants=3 passed=1')


if __name__=='__main__':main()
