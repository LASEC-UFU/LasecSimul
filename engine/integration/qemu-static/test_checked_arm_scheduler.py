"""Freeze and test the Core C++ adapter on the real Scheduler worker.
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
    for key in ('library','descriptor','build','dist','output','preserved'):
        p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args();library=json.loads(a.library.read_text());dll=Path(library['dll'])
    assert library['passed'] and sha(dll)==library['dllSha256']
    for path,digest in library['sourceBindings'].items():assert sha(path)==digest,path
    protected={item['path']:item['sha256'] for item in json.loads(a.preserved.read_text())}
    # The five production/baseline artifacts use an absolute-path SHA map.
    assert isinstance(protected,dict) and len(protected)==5
    for path,digest in protected.items():assert sha(path)==digest,path
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    pending=[ROOT/'core/CMakeLists.txt',ROOT/'core/test/core/mcu/CheckedCpuSchedulerTest.cpp',
             ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/src/simulation/Scheduler.cpp',
             Path(__file__),a.library,a.descriptor,a.preserved]
    data={}
    include_roots=[ROOT/'core/include',ROOT/'core/src',ROOT/'engine/cpu/include']
    while pending:
        path=pending.pop().resolve()
        if path in data:continue
        data[path]=path.read_bytes()
        if path.suffix not in ('.cpp','.hpp','.h'):continue
        for name in re.findall(r'^\s*#include\s+"([^"]+)"',data[path].decode(),re.M):
            matches=[base/name for base in [path.parent,*include_roots] if (base/name).is_file()]
            assert matches,(path,name)
            pending.append(matches[0])
    bindings={str(path):hashlib.sha256(value).hexdigest() for path,value in data.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(bindings,indent=2))
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(path):str(i) for i,path in enumerate(data)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as z:
        for i,value in enumerate(data.values()):z.writestr(str(i),value)
    commands=[['cmake','-S',str(ROOT/'core'),'-B',str(a.build)],
              ['cmake','--build',str(a.build),'--config','Release','--target','checked_cpu_scheduler_test']]
    for i,command in enumerate(commands):
        with (dist/f'build-{i}.log').open('wb') as log:
            r=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        assert r.returncode==0,('build failed',i)
    exe=dist/'checked_cpu_scheduler_test.exe'
    shutil.copy2(a.build/'Release/checked_cpu_scheduler_test.exe',exe)
    runs=[]
    for clock in ('legacy','rational'):
        for rate,mode in [(rate,'normal') for rate in ('1','1.5','2','2.5','3','0')]+[('0','throw')]:
            env=os.environ.copy()
            env['LASECSIMUL_LQEMU_CLOCK']=clock
            command=[str(exe),str(dll),str(a.descriptor),rate]+(['throw'] if mode=='throw' else [])
            try:
                r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=35)
                output=r.stdout;code=r.returncode;timed_out=False
            except subprocess.TimeoutExpired as e:output=e.stdout or b'';code=None;timed_out=True
            log=dist/f'case-{len(runs)}.log';log.write_bytes(output)
            expected=b'callbackFailure=1' if mode=='throw' else b'instructions=12 callbackFailure=0 trace=write@438;input@450;read@500;irq@750;'
            ok=code==0 and expected in output
            runs.append(dict(clock=clock,rate=rate,mode=mode,command=command,returncode=code,timedOut=timed_out,
                             passed=ok,output=output.decode(errors='replace'),logSha256=sha(log)))
            print(clock,rate,mode,'passed' if ok else 'FAILED',flush=True)
    assert all(path.read_bytes()==value for path,value in data.items())
    for path,digest in protected.items():assert sha(path)==digest,path
    assert sha(dll)==library['dllSha256']
    result=dict(passed=all(r['passed'] for r in runs),runs=runs,sourceBindings=bindings,buildCommands=commands,
                executable=str(exe),executableSha256=sha(exe),dll=str(dll),dllSha256=sha(dll),preserved=protected,
                sourceZipSha256=sha(dist/'prebuild-sources.zip'),
                scope='Core C++ loader and actual Scheduler worker; fixed fixture grants and 16MHz M4F; trace invariance, not sustained rate acceptance; no default MCU selection or unload')
    a.output.write_text(json.dumps(result,indent=2)+'\n')
    return 0 if result['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
