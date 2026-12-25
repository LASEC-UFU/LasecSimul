"""Verify rebuilt FPGA clients, legacy VPI compatibility and the wait watchdog.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('core-report','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    core=json.loads(a.core_report.read_text());assert core['passed']
    protected={str(a.core_report.resolve()):sha(a.core_report)}
    for group in ('inputs','protected','artifacts'):
        for name,h in core[group].items():assert sha(name)==h,name;protected[name]=h
    source=ROOT/'engine/tests/fpga_wait_watchdog.cpp'
    files=[source,Path(__file__).resolve(),Path(__file__).with_name('test_service_api.py')]
    inputs={str(f):sha(f) for f in files};artifacts={};commands=[];own=out/'source';own.mkdir()
    for f in files:shutil.copy2(f,own/f.name)
    def run(name,cmd,env):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=log.name,logSha256=sha(log)));save(out/'commands.json',commands)
        text=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==0 and 'PULADO' not in text,(name,text[-3000:]);return text
    for compiler in ('gcc','msvc'):
        env=vc_environment() if compiler=='msvc' else dict(os.environ)
        for name in list(env):
            if name.startswith(('LASECSIMUL_TEST_','LASECSIMUL_FPGA_','LASECSIMUL_LQEMU_','LQEMU_')):env.pop(name)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
        build=Path(core['builds'][compiler]['path'])
        for target in ('ghdl_arena_bridge_test','ghdl_backend_real_ghdl_test','ghdl_lockstep_real_ghdl_test','fpga_component_real_ghdl_test'):
            exe=build/(target+'.exe');assert sha(exe)==core['artifacts'][str(exe)]
            run(compiler+'-'+target,[exe],env)
        directory=out/compiler;directory.mkdir();exe=directory/'watchdog.exe'
        template=next(c['command'] for c in core['commands'] if c['name']==compiler+'-benchmark-build')
        cmd=[]
        for i,arg in enumerate(template):
            if arg==str(ROOT/'engine/tests/core_checked_irq_bench.cpp'):cmd.append(str(source))
            elif arg.startswith('/Fo'):cmd.append('/Fo'+str(directory)+'/')
            elif arg.startswith('/Fe'):cmd.append('/Fe'+str(exe))
            elif i>0 and template[i-1]=='-o':cmd.append(str(exe))
            else:cmd.append(arg)
        run(compiler+'-watchdog-build',cmd,env);artifacts[str(exe)]=sha(exe)
        text=run(compiler+'-watchdog',[exe],env);assert 'FPGA_WAIT_WATCHDOG modes=6' in text
    for name,h in {**inputs,**protected,**artifacts}.items():assert sha(name)==h,name
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        coreCompilers=['gcc','msvc'],legacyVpiRegressionProcesses=8,watchdogModesPerCompiler=6,
        compilerJobs=1,testsSequential=True,nativeProviderRebuilt=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,legacyVpiProcesses=8,watchdogModes=12)))


if __name__=='__main__':main()
