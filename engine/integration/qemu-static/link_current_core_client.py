"""Link a checked client to the immutable current production Main graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
from build_current_irq_benchmark import tokens
from test_service_api import ROOT, sha, save, vc_environment


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('core','source','output'):
        parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--dma-preflight-control',action='store_true')
    parser.add_argument('--command-direct-control',action='store_true')
    parser.add_argument('--peripheral-controls',action='store_true')
    parser.add_argument('--memory-owner-control',action='store_true')
    parser.add_argument('--owned-memory-controls',action='store_true')
    args=parser.parse_args();report=json.loads(args.core.read_text(encoding='utf-8'))
    assert not args.memory_owner_control or args.peripheral_controls
    assert not args.owned_memory_controls or args.memory_owner_control
    assert report['passed'] and report['productionMain']
    protected={}
    for group in ('inputs','protected','artifacts'):
        for file,digest in report[group].items():
            assert sha(file)==digest,file;protected[file]=digest
    out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    build=Path(report['core']).parent;source=args.source.resolve()
    inputs={str(file.resolve()):sha(file) for file in (args.core,source,Path(__file__),Path(__file__).with_name('build_current_irq_benchmark.py'))}
    env=vc_environment();env['VSLANG']='1033';env['PATH']='C:/Program Files/CMake/bin;C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH'];commands=[];artifacts={}
    rows=json.loads((build/'compile_commands.json').read_text(encoding='utf-8'))

    def run(name,command,cwd=out):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=240)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=result.returncode,log=str(log)))
        artifacts[str(log)]=sha(log);save(out/'commands.json',commands)
        assert not result.returncode,log
        return log.read_text(encoding='utf-8',errors='replace')

    def compile(name,original,template,body=None,override=None):
        copy=out/(name+'.cpp');copy.write_bytes(original.read_bytes() if body is None else body.encode())
        inputs[str(original)]=sha(original);artifacts[str(copy)]=sha(copy)
        row=next(row for row in rows if Path(row['file']).resolve()==template.resolve())
        command=tokens(row['command']);command[-1]=str(copy);obj=out/(name+'.obj');dep=out/(name+'.deps.json')
        command=['/Fo'+str(obj) if item.startswith('/Fo') else '/Fd'+str(out/(name+'.pdb')) if item.startswith('/Fd') else item for item in command]
        command[1:1]=[*(['/I'+str(override)] if override else []),'/sourceDependencies',str(dep),'/I'+str(ROOT/'core/src/mcu/lqemu'),'/I'+str(original.parent)]
        run('compile-'+name,command)
        for file in json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes']:
            inputs[str(Path(file).resolve())]=sha(file)
        for file in (obj,dep):artifacts[str(file)]=sha(file)
        return obj

    client=compile('client',source,ROOT/'core/src/main.cpp')
    text=run('link-template',['cmake','--build',build,'--target','lasecsimul-core','--','-t','commands'],build).splitlines()[-1]
    assert ' -- ' in text and text.endswith(' && cd ."')
    link=tokens(text.split(' -- ',1)[1].removesuffix(' && cd ."'))
    link.remove(next(item for item in link if item.endswith('main.cpp.obj')))
    for index,item in enumerate(link):
        if item.endswith(('.obj','.lib')):
            file=(build/item).resolve()
            if file.is_file():assert sha(file)==protected[str(file)],file;link[index]=str(file)
    inputs[link[0]]=sha(link[0]);variants=[('normal',[])];variant_clients={}
    if args.dma_preflight_control:
        original=ROOT/'core/src/mcu/lqemu/CheckedStm32GpioAdapter.cpp';body=original.read_text(encoding='utf-8')
        old='void advanceDma(uint64_t at){memory.guardAccess(true);'
        assert body.count(old)==1
        changed=compile('omit-dma-preflight',original,original,body.replace(old,'void advanceDma(uint64_t at){'))
        variants.append(('omit-dma-preflight',[changed]))
    if args.command_direct_control:
        original=ROOT/'core/src/session/SimulationSession.cpp';body=original.read_text(encoding='utf-8')
        old='        auto application=m_commandQueue.beginDirect();\n        command(*this);\n        (void)application.acceptedAt(m_scheduler.nowNs());'
        assert body.count(old)==1
        changed=compile('omit-command-direct',original,original,body.replace(old,'        command(*this);'))
        variants.append(('omit-command-direct',[changed]))
    if args.peripheral_controls:
        original=ROOT/'core/src/mcu/lqemu/CheckedStm32GpioAdapter.cpp';body=original.read_text(encoding='utf-8')
        controls={
            'omit-peripheral-timer-guard':('uint64_t readCheckedAt(uint64_t a,uint64_t now) override {m_signals->access.beforeMutation();','uint64_t readCheckedAt(uint64_t a,uint64_t now) override {'),
            'extend-peripheral-deadline':('next=std::min(next,bound);','next=bound;')}
        for name,(old,new) in controls.items():
            assert body.count(old)==1
            variants.append((name,[compile(name,original,original,body.replace(old,new))]))
        original=ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp';body=original.read_text(encoding='utf-8')
        old='        if(!m_acceptedAccess.available()){\n            if(m_inputSource)(void)m_inputSource->invalidate();\n            throw std::logic_error("accepted peripheral inputs are private or retired");\n        }'
        assert body.count(old)==1
        variants.append(('latch-peripheral-refusal',[compile('latch-peripheral-refusal',original,original,body.replace(old,''))]))
        if args.memory_owner_control:
            old='            (void)m_memoryInput->publish(at,*deadline);'
            assert body.count(old)==1
            changed=body.replace(old,old+'\n        if(m_memoryOwnershipInput)(void)m_memoryOwnershipInput->publish(at,*deadline);')
            variants.append(('publish-untracked-memory-owners',[compile('publish-untracked-memory-owners',original,original,changed)]))
    if args.owned_memory_controls:
        original=ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp';body=original.read_text(encoding='utf-8')
        old='if(!map.managed){m_allMemoryManaged=false;continue;}'
        assert body.count(old)==1
        variants.append(('accept-mixed-memory-ownership',[compile('accept-mixed-memory-ownership',original,original,body.replace(old,'if(!map.managed){continue;}'))]))
        original=ROOT/'core/src/mcu/lqemu/SessionChecked.cpp';body=original.read_text(encoding='utf-8')
        old='owned.managedMemory=true;';assert body.count(old)==2
        variants.append(('bypass-session-owned-file',[compile('bypass-session-owned-file',original,original,body.replace(old,'owned.managedMemory=false;'))]))
        original=ROOT/'core/src/mcu/CheckedMemoryStorage.hpp';body=original.read_text(encoding='utf-8')
        old='if(!live || m_thread!=std::this_thread::get_id() || !m_access.available())';assert body.count(old)==1
        directory=out/'omit-owned-observation';header=directory/'mcu/CheckedMemoryStorage.hpp';header.parent.mkdir(parents=True)
        header.write_bytes(body.replace(old,'if(!live || m_thread!=std::this_thread::get_id())').encode('utf-8'))
        inputs[str(original)]=sha(original);artifacts[str(header)]=sha(header)
        variant_clients['omit-owned-observation']=compile('omit-owned-observation',source,ROOT/'core/src/main.cpp',override=directory)
        variants.append(('omit-owned-observation',[]))
    binaries={}
    for name,extra in variants:
        executable=out/(name+'.exe');mapfile=out/(name+'.map')
        command=['/out:'+str(executable) if item.lower().startswith('/out:') else
                 '/pdb:'+str(out/(name+'.pdb')) if item.lower().startswith('/pdb:') else
                 '/implib:'+str(out/(name+'.lib')) if item.lower().startswith('/implib:') else item for item in link]
        if name=='omit-command-direct':
            replaced=[item for item in command if Path(item).name=='SimulationSession.cpp.obj'];assert len(replaced)==1
            command.remove(replaced[0])
        command += [str(variant_clients.get(name,client)),*map(str,extra),'/MAP:'+str(mapfile)]
        run('link-'+name,command)
        if name=='omit-dma-preflight':assert not re.search(r'lqemu_checked_host[^\s]*:CheckedStm32GpioAdapter\.cpp\.obj',mapfile.read_text(errors='replace'),re.I)
        if name=='omit-command-direct':assert 'omit-command-direct.obj' in mapfile.read_text(errors='replace')
        if name in ('omit-peripheral-timer-guard','extend-peripheral-deadline'):
            assert not re.search(r'lqemu_checked_host[^\s]*:CheckedStm32GpioAdapter\.cpp\.obj',mapfile.read_text(errors='replace'),re.I)
        if name in ('latch-peripheral-refusal','publish-untracked-memory-owners','accept-mixed-memory-ownership'):
            assert not re.search(r'lqemu_checked_host[^\s]*:McuComponentChecked\.cpp\.obj',mapfile.read_text(errors='replace'),re.I)
        if name=='bypass-session-owned-file':
            assert not re.search(r'lqemu_checked_host[^\s]*:SessionChecked\.cpp\.obj',mapfile.read_text(errors='replace'),re.I)
        binaries[name]=str(executable)
        for file in (executable,mapfile):artifacts[str(file)]=sha(file)
    for group in (inputs,protected,artifacts):
        for file,digest in group.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,
        binaries=binaries,currentCoreObjectGraph=True,productObjectsRebuilt=0,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,binaries=binaries)))


if __name__=='__main__':main()
