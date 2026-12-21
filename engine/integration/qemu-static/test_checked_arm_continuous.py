"""Freeze continuous-input Core tests and execute the actual RC/native path.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile
ROOT=Path(__file__).resolve().parents[3]
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('library','descriptor','fractional','build','dist','output','preserved'):
        p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--smoke',action='store_true');a=p.parse_args()
    lib=json.loads(a.library.read_text());dll=Path(lib['dll']);assert lib['passed'] and sha(dll)==lib['dllSha256']
    for name,digest in lib['sourceBindings'].items():assert sha(name)==digest,name
    protected={r['path']:r['sha256'] for r in json.loads(a.preserved.read_text())}
    for name,digest in protected.items():assert sha(name)==digest,name
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    pending=[ROOT/'core/CMakeLists.txt',Path(__file__),a.library,a.descriptor,a.fractional,a.preserved]
    pending.extend(ROOT/name for name in ('core/src/mcu/lqemu/CheckedCpuSession.cpp','core/src/mcu/lqemu/CheckedCpuScheduler.cpp',
        'core/src/simulation/Scheduler.cpp','engine/core/src/time.c','engine/chips/src/chip.c','engine/chips/src/chip_cpu.c',
        'core/test/core/mcu/CheckedCpuContinuousTest.cpp','core/test/core/mcu/CheckedCpuDriverTest.cpp',
        'core/test/core/mcu/CheckedCpuSchedulerTest.cpp','test/core/simulation/SchedulerTest.cpp'))
    eigen=a.build.resolve()/'_deps/eigen-src'
    # Exact bytes of the established Eigen dependency are retained locally,
    # alongside repository inputs, before compiling the RC matrix fixture.
    pending.extend(p for p in (eigen/'Eigen').rglob('*') if p.is_file())
    pending.extend(eigen.glob('COPYING*'))
    roots=[ROOT/'core/include',ROOT/'core/src',ROOT/'engine/cpu/include',ROOT/'engine/core/include',ROOT/'engine/chips/include']
    data={}
    while pending:
        path=pending.pop().resolve()
        if path in data:continue
        data[path]=path.read_bytes()
        if path.is_relative_to(eigen) or path.suffix not in ('.cpp','.c','.hpp','.h'):continue
        for name in re.findall(r'^\s*#include\s+"([^"]+)"',data[path].decode(),re.M):
            matches=[base/name for base in [path.parent,*roots] if (base/name).is_file()];assert matches,(path,name)
            pending.append(matches[0])
    bindings={str(p):hashlib.sha256(b).hexdigest() for p,b in data.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(bindings,indent=2))
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(i) for i,p in enumerate(data)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as z:
        for i,b in enumerate(data.values()):z.writestr(str(i),b)
    targets=['checked_cpu_continuous_test','checked_cpu_driver_test','checked_cpu_scheduler_test','scheduler_test']
    commands=[['cmake','-S',str(ROOT/'core'),'-B',str(a.build)],['cmake','--build',str(a.build),'--config','Release','--target',*targets]]
    for i,command in enumerate(commands):
        with (dist/f'build-{i}.log').open('wb') as log:r=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        assert not r.returncode,('build',i)
    executables={}
    for name in targets:
        exe=dist/(name+'.exe');shutil.copy2(a.build/'Release'/exe.name,exe);executables[name]=dict(path=str(exe),sha256=sha(exe))
    cases=[('continuous',clock,rate,'normal',a.descriptor) for clock in ('legacy','rational') for rate in ('1','1.5','2','2.5','3','0')]
    cases.extend(('continuous','rational',rate,'normal',a.fractional) for rate in ('0','3'))
    for clock in ('legacy','rational'):
        cases.extend(('driver',clock,rate,'normal',a.descriptor) for rate in ('1','1.5','2','2.5','3','0'))
        cases.extend(('driver',clock,'0',mode,a.descriptor) for mode in ('boundary','small','read-throw','write-throw','commit-throw','cancel'))
        cases.extend(('session',clock,rate,'normal',a.descriptor) for rate in ('1','1.5','2','2.5','3','0'))
        cases.append(('session',clock,'0','throw',a.descriptor))
    cases.extend(('driver','rational',rate,'normal',a.fractional) for rate in ('0','1','3'))
    cases.append(('driver','rational','0','small',a.fractional));cases.append(('scheduler','legacy','0','normal',a.descriptor))
    if a.smoke:cases=[cases[0]]
    runs=[]
    for kind,clock,rate,mode,descriptor in cases:
        name={'continuous':'checked_cpu_continuous_test','driver':'checked_cpu_driver_test','session':'checked_cpu_scheduler_test','scheduler':'scheduler_test'}[kind]
        command=[executables[name]['path']]
        if kind!='scheduler':command+=[str(dll),str(descriptor),rate]+([mode] if kind=='driver' or mode=='throw' else [])
        env=os.environ.copy();env['LASECSIMUL_LQEMU_CLOCK']=clock
        try:
            r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=45)
            output=r.stdout;code=r.returncode;timed_out=False
        except subprocess.TimeoutExpired as e:output=e.stdout or b'';code=None;timed_out=True
        log=dist/f'case-{len(runs)}.log';log.write_bytes(output)
        marker={'continuous':b'Core continuous RC:','driver':b'Core automatic grants:','session':b'Core checked CPU:'}.get(kind)
        ok=code==0 and (kind=='scheduler' or marker in output and b'RCU callbacks drained and thread joined; pending=0' in output)
        runs.append(dict(kind=kind,clock=clock,rate=rate,mode=mode,descriptor=str(descriptor),command=command,
                         passed=ok,returncode=code,timedOut=timed_out,output=output.decode(errors='replace'),logSha256=sha(log)))
        print(kind,clock,rate,mode,'passed' if ok else 'FAILED',flush=True)
    assert all(p.read_bytes()==b for p,b in data.items())
    for name,digest in protected.items():assert sha(name)==digest,name
    assert sha(dll)==lib['dllSha256']
    result=dict(passed=all(r['passed'] for r in runs),runs=runs,sourceBindings=bindings,executables=executables,
                buildCommands=commands,sourceZipSha256=sha(dist/'prebuild-sources.zip'),preserved=protected,
                dll=str(dll),dllSha256=sha(dll),smoke=a.smoke,
                scope='Accepted-step settled timers and fixed-frequency continuous-input driver with production Capacitor/CircuitGroup; no full SimulationSession/McuComponent selection or sustained rate acceptance')
    a.output.write_text(json.dumps(result,indent=2)+'\n');return 0 if result['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
