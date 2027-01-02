"""Link IRQ100k clients to the verified current production Core object graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
from test_service_api import ROOT,sha,save,vc_environment


def tokens(text):
    return [v[1:-1] if v.startswith('"') and v.endswith('"') else v for v in shlex.split(text,posix=False)]


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--profile-stride',type=int,help='Private sampled latency client; never use its factor as throughput evidence')
    a=p.parse_args();reference=json.loads(a.core.read_text(encoding='utf-8'));assert reference['passed'] and reference['productionMain']
    protected={}
    for group in ('inputs','protected','artifacts'):
        for file,digest in reference[group].items():assert sha(file)==digest,file;protected[file]=digest
    # Multi-Config generators keep compile_commands.json and build.ninja at
    # the binary root while placing the production executable under Release/.
    build=Path(reference.get('build',Path(reference['core']).parent));out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.core,Path(__file__),Path(__file__).with_name('test_service_api.py'))}
    env=vc_environment();commands=[];artifacts={}
    def run(name,cmd,cwd=out):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(encoding='utf-8',errors='replace');assert not r.returncode,(name,body[-3000:]);return body
    rows=json.loads((build/'compile_commands.json').read_text(encoding='utf-8'))
    def compile(name,original,body=None):
        template=original if body is not None else ROOT/'core/src/main.cpp'
        row=next(row for row in rows if Path(row['file']).resolve()==template.resolve() and 'CMAKE_INTDIR=\\"Release\\"' in row['command'])
        source=out/(name+'.cpp');source.write_bytes(body.encode('utf-8') if body is not None else original.read_bytes())
        inputs[str(original)]=sha(original);artifacts[str(source)]=sha(source)
        cmd=tokens(row['command']);cmd[-1]=str(source);obj=out/(name+'.obj')
        cmd=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if v.startswith('/Fd') else v for v in cmd]
        cmd[1:1]=['/showIncludes','/I'+str(ROOT/'core/src/mcu/lqemu')];inputs[cmd[0]]=sha(cmd[0])
        text=run('compile-'+name,cmd)
        for line in text.splitlines():
            match=re.match(r'Note: including file:\s+(.*)',line)
            if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
        artifacts[str(obj)]=sha(obj);return obj
    bench=compile('benchmark',ROOT/'engine/tests/core_checked_irq_bench.cpp')
    original=ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp';body=original.read_text(encoding='utf-8')
    for old,new in (
        ('return lqemu::CheckedCpuScheduler::Read{value,[this,at]{afterIo(at);}};',
         'std::fprintf(stderr,"irqMmio=R,%llu,%u,%u,%u\\n",static_cast<unsigned long long>(at),address,size,value);\n                return lqemu::CheckedCpuScheduler::Read{value,[this,at]{afterIo(at);}};'),
        ('if(size!=4)subword->writeCheckedWidth(address,value,size,at);else module->writeRegisterAt(address,value,at);m_owner.collectSpiWireLocked(*module);',
         'if(size!=4)subword->writeCheckedWidth(address,value,size,at);else module->writeRegisterAt(address,value,at);m_owner.collectSpiWireLocked(*module);\n                    std::fprintf(stderr,"irqMmio=W,%llu,%u,%u,%u\\n",static_cast<unsigned long long>(at),address,size,value);')):
        assert body.count(old)==1,old;body=body.replace(old,new)
    trace=compile('mmio-trace',original,'#include <cstdio>\n'+body)
    profiled=[]
    if a.profile_stride is not None:
        from profile_checked_irq import HEADER
        assert 2<=a.profile_stride<=4096
        header=out/'phase.hpp';header.write_bytes(HEADER.replace('slot.calls%64','slot.calls%'+str(a.profile_stride)).encode('utf-8'))
        inputs[str(Path(__file__).with_name('profile_checked_irq.py'))]=sha(Path(__file__).with_name('profile_checked_irq.py'))
        artifacts[str(header)]=sha(header)
        specs={
            'CheckedCpuSession.cpp':[(r'int CheckedCpuSession::'+name+r'\([^\n]+\)\n\{',index) for name,index in [('run',1),('idle',2),('queryIdle',3),('cycles',4)]],
            'CheckedCpuScheduler.cpp':[(r'void CheckedCpuScheduler::pump\(\) noexcept\n\{',0),(r'void CheckedCpuScheduler::account\([^\n]+\)\n\{',5)]}
        for name,hooks in specs.items():
            file=ROOT/'core/src/mcu/lqemu'/name;body=file.read_text(encoding='utf-8')
            for pattern,index in hooks:
                body,count=re.subn(pattern,lambda match:match[0]+'\n    irq_profile::Scope phase('+str(index)+');',body)
                assert count==1,(name,pattern,count)
            profiled.append(compile('phase-'+file.stem,file,'#include "phase.hpp"\n'+body))
    ninja=run('link-template',['C:/Program Files/CMake/bin/cmake.exe','--build',build,'--target','lasecsimul-core','--','-t','commands'],build).splitlines()[-1]
    assert ' -- ' in ninja and ninja.endswith(' && cd ."')
    link=tokens(ninja.split(' -- ',1)[1].removesuffix(' && cd ."'))
    # Ninja Multi-Config exposes its link inputs in a transient response file.
    # Reconstruct that file from the production target object directory and
    # checked host archive, both sealed in the current Core manifest.
    response=next((value for value in link if value.startswith('@')),None)
    if response:
        link.remove(response)
        main_objects=sorted((build/'CMakeFiles/lasecsimul-core.dir/Release').rglob('*.obj'))
        checked_lib=build/'Release/lqemu_checked_host.lib'
        assert len(main_objects)==85 and checked_lib.is_file()
        link.extend(str(path.relative_to(build)) for path in main_objects)
        link.append(str(checked_lib.relative_to(build)))
    entry=next(v for v in link if v.endswith('main.cpp.obj'));link.remove(entry)
    for i,value in enumerate(link):
        if value.endswith(('.obj','.lib')):
            file=(build/value).resolve()
            if file.is_file():assert sha(file)==protected[str(file)],file;link[i]=str(file)
    inputs[link[0]]=sha(link[0]);binaries={}
    variants=[('benchmark',[]),('traced',[trace])]
    if profiled:variants.append(('profiled',profiled))
    for name,extra in variants:
        exe=out/(name+'.exe');mapfile=out/(name+'.map')
        cmd=['/out:'+str(exe) if v.lower().startswith('/out:') else '/pdb:'+str(out/(name+'.pdb')) if v.lower().startswith('/pdb:') else '/implib:'+str(out/(name+'.lib')) if v.lower().startswith('/implib:') else v for v in link]
        cmd += [str(bench),*map(str,extra),'Advapi32.lib','/MAP:'+str(mapfile)];run('link-'+name,cmd)
        if name=='traced':assert not re.search(r'lqemu_checked_host[^\s]*:McuComponentChecked\.cpp\.obj',mapfile.read_text(errors='replace'),re.I)
        binaries[name]=str(exe);artifacts[str(exe)]=sha(exe);artifacts[str(mapfile)]=sha(mapfile)
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,build=str(build),inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,binaries=binaries,
        currentCoreObjectGraph=True,productObjectsRebuilt=0,privateTraceUnits=1,privateProfileUnits=len(profiled),profileStride=a.profile_stride,benchmarkUnits=1,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,binaries=binaries)))


if __name__=='__main__':main()
