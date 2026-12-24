"""Portable monitor FIFO: bounded RAM, large backlog, I/O faults and OS cleanup.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    paths=[ROOT/name for name in ('core/include/lasecsimul/MonitorByteQueue.hpp','core/src/mcu/MonitorByteQueue.cpp',
        'core/test/core/mcu/MonitorByteQueueTest.cpp','engine/integration/qemu-static/test_service_api.py')]+[Path(__file__).resolve()]
    inputs={str(path):sha(path) for path in paths};commands=[];artifacts={};runs=[]
    for path in paths:
        copy=out/'source'/path.relative_to(ROOT);copy.parent.mkdir(parents=True,exist_ok=True);copy.write_bytes(path.read_bytes())
    # The Windows implementation must use the user's Unicode temp directory,
    # not CRT tmpfile_s's drive-root location.
    temporary=out/'temporary files - á';temporary.mkdir()
    msvc=vc_environment()

    def run(name,command,env):
        command=list(map(str,command));start=time.monotonic()
        r=subprocess.run(command,cwd=out,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
        log=out/(name+'.log');log.write_bytes(r.stdout)
        commands.append(dict(name=name,command=command,returncode=r.returncode,seconds=time.monotonic()-start,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,r.stdout.decode(errors='replace'))
        return r.stdout.decode(errors='replace')

    for compiler in ('gcc','msvc'):
        env=dict(os.environ) if compiler=='gcc' else dict(msvc)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];compile_env=dict(env)
        env['TMP']=env['TEMP']=str(temporary)
        cc=Path('C:/SourceCode/tools/msys64/ucrt64/bin/g++.exe') if compiler=='gcc' else Path(shutil.which('cl',path=env['PATH']))
        inputs[str(cc)]=sha(cc);directory=out/compiler;directory.mkdir();exe=directory/'queue.exe'
        source=ROOT/'core/test/core/mcu/MonitorByteQueueTest.cpp';implementation=ROOT/'core/src/mcu/MonitorByteQueue.cpp'
        if compiler=='gcc':command=[cc,'-std=c++20','-Wall','-Wextra','-Werror','-O2','-static','-I'+str(ROOT/'core/include'),source,implementation,'-o',exe]
        else:command=[cc,'/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/I'+str(ROOT/'core/include'),source,implementation,'/Fo'+str(directory)+'/', '/Fe'+str(exe)]
        run(compiler+'-build',command,compile_env);artifacts[str(exe)]=sha(exe)
        text=run(compiler+'-run',[exe],env);assert 'long=17000000' in text and 'drain=rollback' in text and 'payloadLimit=32768' in text
        assert not list(temporary.iterdir()),'temporary files remained after normal cleanup'
        ready=directory/'ready.txt';command=[str(exe),'--hold',str(ready)]
        process=subprocess.Popen(command,cwd=out,env=env,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        try:
            end=time.monotonic()+10
            while not ready.exists():
                assert process.poll() is None,'cleanup child exited before opening its spool'
                assert time.monotonic()<end,'cleanup child did not become ready';time.sleep(.01)
            opened=[str(path.name) for path in temporary.iterdir()];assert opened,'no live temporary file observed'
            process.kill();data=process.communicate(timeout=10)[0];assert process.returncode!=0
            end=time.monotonic()+5
            while list(temporary.iterdir()) and time.monotonic()<end:time.sleep(.01)
            assert not list(temporary.iterdir()),'OS did not remove spool after process termination'
            log=out/(compiler+'-terminated.log');log.write_bytes(data)
            runs.append(dict(compiler=compiler,passed=True,output=text.strip(),payloadMemoryBytes=32768,
                longBytes=17000000,temporaryDirectory=str(temporary),normalCleanup=True,abnormalCleanup=True,
                observedFiles=opened,ownedProcessPid=process.pid,terminatedReturncode=process.returncode,terminationLogSha256=sha(log)))
            save(out/'runs.json',runs)
        finally:
            if process.poll() is None:process.kill();process.communicate(timeout=10)
    for path,digest in {**inputs,**artifacts}.items():assert sha(path)==digest,path
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,runs=runs,
        compilerJobs=1,testsSequential=True,boundedPayloadMemoryBytes=32768,powerLossDurability=False))
    print(json.dumps(dict(passed=True,compilers=2,longBytesPerCompiler=17000000,normalAndAbnormalCleanup=True,output=str(out))))


if __name__=='__main__':main()
