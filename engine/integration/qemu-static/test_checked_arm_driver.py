"""Freeze Core automatic grants and test real native execution on its worker.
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
    p.add_argument('--smoke',action='store_true')
    p.add_argument('--control',choices=('equal-deadline','eager-write','ignore-due-input'))
    a=p.parse_args()
    lib=json.loads(a.library.read_text());dll=Path(lib['dll']);assert lib['passed'] and sha(dll)==lib['dllSha256']
    for path,digest in lib['sourceBindings'].items():assert sha(path)==digest,path
    protected={r['path']:r['sha256'] for r in json.loads(a.preserved.read_text())}
    for path,digest in protected.items():assert sha(path)==digest,path
    dist=a.dist.resolve();dist.mkdir(parents=True,exist_ok=False)
    pending=[ROOT/'core/CMakeLists.txt',ROOT/'core/test/core/mcu/CheckedCpuDriverTest.cpp',
             ROOT/'core/test/core/mcu/CheckedCpuSchedulerTest.cpp',ROOT/'core/src/simulation/Scheduler.cpp',
             ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp',
             ROOT/'engine/core/src/time.c',ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c',
             Path(__file__),a.library,a.descriptor,a.fractional,a.preserved]
    roots=[ROOT/'core/include',ROOT/'core/src',ROOT/'engine/cpu/include',ROOT/'engine/core/include',ROOT/'engine/chips/include']
    build=a.build
    if a.control:
        # Compile a frozen mutation in an isolated MSVC project. Never patch
        # the repository or accepted DLL while testing a negative control.
        project=dist/'project';project.mkdir();build=dist/'build'
        source=(ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp').read_text(encoding='utf-8')
        if a.control=='equal-deadline':
            assert source.count('lq_clock_budget_before(&m_clock,deadline)')==2
            source=source.replace('lq_clock_budget_before(&m_clock,deadline)','lq_clock_budget(&m_clock,deadline)')
        elif a.control=='eager-write':
            old='commit(ns,[this,a,v,s,ns]{m_board.write(a,v,s,ns);});out.exit=true;'
            assert source.count(old)==1;source=source.replace(old,'m_board.write(a,v,s,ns);out.exit=true;')
        else:
            source=source.replace('const uint64_t horizon=m_scheduler.nextLoudEventSnapshotNs();','uint64_t horizon=m_scheduler.nextLoudEventSnapshotNs();')
            old='if(horizon<=now){arm(now);return;}'
            assert source.count(old)==1;source=source.replace(old,'if(horizon<=now)horizon=UINT64_MAX;')
        variant=project/'CheckedCpuScheduler.cpp';variant.write_text(source,encoding='utf-8')
        quote=lambda value:json.dumps(Path(value).as_posix())
        units=[ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',variant,ROOT/'engine/core/src/time.c',
               ROOT/'engine/chips/src/chip.c',ROOT/'engine/chips/src/chip_cpu.c']
        cmake='cmake_minimum_required(VERSION 3.20)\nproject(CheckedControl LANGUAGES C CXX)\nset(CMAKE_CXX_STANDARD 20)\nadd_compile_options(/EHsc)\n'
        cmake+='add_library(host STATIC '+ ' '.join(map(quote,units))+')\n'
        roots.append(ROOT/'core/src/mcu/lqemu')
        cmake+='target_include_directories(host PUBLIC '+' '.join(map(quote,roots))+')\n'
        for name,test in [('checked_cpu_driver_test','CheckedCpuDriverTest.cpp'),('checked_cpu_scheduler_test','CheckedCpuSchedulerTest.cpp')]:
            cmake+='add_executable('+name+' '+quote(ROOT/'core/test/core/mcu'/test)+' '+quote(ROOT/'core/src/simulation/Scheduler.cpp')+')\n'
            cmake+='target_link_libraries('+name+' PRIVATE host)\n'
        cmake_path=project/'CMakeLists.txt';cmake_path.write_text(cmake)
        pending.extend((variant,cmake_path))
    data={}
    while pending:
        path=pending.pop().resolve()
        if path in data:continue
        data[path]=path.read_bytes()
        if path.suffix not in ('.cpp','.c','.hpp','.h'):continue
        for name in re.findall(r'^\s*#include\s+"([^"]+)"',data[path].decode(),re.M):
            matches=[base/name for base in [path.parent,*roots] if (base/name).is_file()]
            assert matches,(path,name)
            pending.append(matches[0])
    manifest={str(p):hashlib.sha256(b).hexdigest() for p,b in data.items()}
    (dist/'prebuild-sources.json').write_text(json.dumps(manifest,indent=2))
    (dist/'prebuild-source-members.json').write_text(json.dumps({str(p):str(i) for i,p in enumerate(data)},indent=2))
    with zipfile.ZipFile(dist/'prebuild-sources.zip','w',zipfile.ZIP_DEFLATED) as z:
        for i,b in enumerate(data.values()):z.writestr(str(i),b)
    configure=['cmake','-S',str(project if a.control else ROOT/'core'),'-B',str(build)]
    if a.control:configure+=['-G','Visual Studio 17 2022','-A','x64']
    commands=[configure,['cmake','--build',str(build),'--config','Release','--target','checked_cpu_driver_test','checked_cpu_scheduler_test']]
    for i,command in enumerate(commands):
        with (dist/f'build-{i}.log').open('wb') as log:r=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        assert not r.returncode,('build',i)
    executables={}
    for name in ('checked_cpu_driver_test','checked_cpu_scheduler_test'):
        exe=dist/(name+'.exe');shutil.copy2(build/'Release'/exe.name,exe);executables[name]=dict(path=str(exe),sha256=sha(exe))
    cases=[]
    for clock in ('legacy','rational'):
        cases.extend(('driver',clock,rate,'normal',a.descriptor) for rate in ('1','1.5','2','2.5','3','0'))
        cases.extend(('driver',clock,'0',mode,a.descriptor) for mode in ('boundary','small','read-throw','write-throw','commit-throw','cancel'))
        cases.extend(('session',clock,rate,'normal',a.descriptor) for rate in ('1','1.5','2','2.5','3','0'))
        cases.append(('session',clock,'0','throw',a.descriptor))
    cases.extend(('driver','rational',rate,'normal',a.fractional) for rate in ('0','1','3'))
    cases.append(('driver','rational','0','small',a.fractional))
    if a.smoke:cases=[('driver','legacy','0','normal',a.descriptor)]
    if a.control:cases=[('driver','legacy','0','boundary' if a.control=='equal-deadline' else 'normal',a.descriptor)]
    runs=[]
    for kind,clock,rate,mode,descriptor in cases:
        name='checked_cpu_driver_test' if kind=='driver' else 'checked_cpu_scheduler_test'
        command=[executables[name]['path'],str(dll),str(descriptor),rate]+([mode] if kind=='driver' or mode=='throw' else [])
        env=os.environ.copy();env['LASECSIMUL_LQEMU_CLOCK']=clock
        try:
            r=subprocess.run(command,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=35)
            output=r.stdout;code=r.returncode;timed_out=False
        except subprocess.TimeoutExpired as e:output=e.stdout or b'';code=None;timed_out=True
        log=dist/f'case-{len(runs)}.log';log.write_bytes(output)
        marker=b'Core automatic grants:' if kind=='driver' else b'Core checked CPU:'
        ok=(code==1 and marker not in output if a.control else code==0 and marker in output)
        ok=ok and b'RCU callbacks drained and thread joined; pending=0' in output
        runs.append(dict(kind=kind,clock=clock,rate=rate,mode=mode,descriptor=str(descriptor),command=command,
                         passed=ok,returncode=code,timedOut=timed_out,output=output.decode(errors='replace'),logSha256=sha(log)))
        print(kind,clock,rate,mode,'passed' if ok else 'FAILED',flush=True)
    assert all(p.read_bytes()==b for p,b in data.items())
    for path,digest in protected.items():assert sha(path)==digest,path
    assert sha(dll)==lib['dllSha256']
    result=dict(passed=all(r['passed'] for r in runs),runs=runs,sourceBindings=manifest,executables=executables,
                buildCommands=commands,sourceZipSha256=sha(dist/'prebuild-sources.zip'),preserved=protected,
                dll=str(dll),dllSha256=sha(dll),libraryReportSha256=sha(a.library),smoke=a.smoke,control=a.control,
                scope='Automatic queue horizon/clock grants with deferred MMIO on actual Scheduler worker; native timers retained, fixed frequency, no default MCU selection or sustained throughput acceptance')
    a.output.write_text(json.dumps(result,indent=2)+'\n');return 0 if result['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
