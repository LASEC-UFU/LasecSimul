"""Check atomic retirement at accepted time, without admitting future time.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import concurrent.futures
import json
from pathlib import Path
import shutil
import subprocess
from native_packet_sdk import environment,sha,save
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--input-domain',action='store_true',help='Include declared-input windows, native rollback and altered-ledger controls')
    p.add_argument('--borrowed-access',action='store_true',help='Include real borrowed-memory barriers and failed-restoration controls')
    p.add_argument('--cpu-access',action='store_true',help='Include token-bound real CPU access, retry and callback reentry')
    p.add_argument('--command-input',action='store_true',help='Include real command ingress/application and continuous empty-source promises')
    p.add_argument('--peripheral-input',action='store_true',help='Include prepared input publication and peripheral mutation metadata guards')
    p.add_argument('--memory-input',action='store_true',help='Include guarded-controller readiness without covering other storage owners')
    p.add_argument('--owned-memory',action='store_true',help='Include encapsulated storage copies and hostile borrowed-view/permission controls')
    p.add_argument('--compiler-jobs',type=int,choices=(1,2),default=2)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    assert not a.borrowed_access or a.input_domain
    assert not a.cpu_access or a.borrowed_access
    assert not a.command_input or a.cpu_access
    assert not a.peripheral_input or a.command_input
    assert not a.memory_input or a.peripheral_input
    assert not a.owned_memory or a.memory_input
    assert native['passed'];provider=Path(native['provider']);descriptor=a.descriptor.resolve()
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    base=ROOT/'core/test/core/simulation'
    sources={
        'scheduler':ROOT/'core/src/simulation/Scheduler.cpp',
        'session':ROOT/'core/src/mcu/lqemu/CheckedCpuSession.cpp',
        'service':ROOT/'core/src/mcu/lqemu/CheckedCpuService.cpp',
        'accepted':base/'SchedulerAcceptedCommitTest.cpp',
        'accessinterrupt':base/'SchedulerAccessInterruptTest.cpp',
        'access':base/'SchedulerSpeculationAccessTest.cpp',
        'interrupt':base/'SchedulerSpeculationInterruptTest.cpp',
        'poll':base/'SchedulerSpeculationPollTest.cpp',
        'frontier':base/'SchedulerSpeculationFrontierTest.cpp',
        'retention':base/'SchedulerOwnerRetentionTest.cpp',
        'general':ROOT/'test/core/simulation/SchedulerTest.cpp',
        'nativeaccess':ROOT/'engine/tests/core_checked_access_reservation.cpp',
        'nativecommit':ROOT/'engine/tests/core_checked_accepted_commit.cpp'}
    if a.input_domain:
        sources.update(inputdomain=base/'SchedulerInputDomainTest.cpp',nativedomain=ROOT/'engine/tests/core_checked_input_domain.cpp')
    if a.borrowed_access:
        sources.update(borrowedview=base/'SchedulerBorrowedAccessTest.cpp',
            memoryguard=ROOT/'core/test/core/mcu/CheckedMemoryGuardTest.cpp',
            nativeborrowed=ROOT/'engine/tests/core_checked_borrowed_memory.cpp',
            memorybus=ROOT/'core/src/mcu/lqemu/CheckedMemoryBus.cpp',memorycore=ROOT/'engine/core/src/memory.c')
    if a.cpu_access:sources['nativecpuaccess']=ROOT/'engine/tests/core_checked_cpu_access.cpp'
    if a.command_input:sources.update(commandinput=base/'CommandQueueInputTest.cpp',nativecommands=ROOT/'engine/tests/core_checked_command_inputs.cpp')
    if a.peripheral_input:sources['preparedinputs']=base/'SchedulerPreparedInputsTest.cpp'
    if a.memory_input:sources['memoryinputs']=ROOT/'core/test/core/mcu/CheckedMemoryInputsTest.cpp'
    if a.owned_memory:sources['ownedstorage']=ROOT/'core/test/core/mcu/CheckedMemoryStorageTest.cpp'
    inputs={str(f.resolve()):sha(f) for f in [a.native,descriptor,provider,Path(__file__),*sources.values()]}
    # Compiler groups run independently, at most one compiler each. No
    # throughput timing is collected while either group is active.
    def compiler_group(label):
        folder=out/label;folder.mkdir();commands=[];artifacts={};closures={};cases=[];objects={};exes={}
        env=environment(Path(native['sdkRoot'])) if label=='gcc' else vc_environment()
        for key in list(env):
            if key.startswith(('LQEMU_','LASECSIMUL_')):env.pop(key)
        env.update(LASECSIMUL_LQEMU_CLOCK='rational',VSLANG='1033')
        compiler=Path(native['sdkRoot'])/'bin/g++.exe' if label=='gcc' else Path(shutil.which('cl.exe',path=env['PATH']))
        compiler_hash={str(compiler):sha(compiler)}
        def run(name,cmd,negative=False):
            cmd=list(map(str,cmd));log=folder/(name+'.log')
            with log.open('wb') as stream:r=subprocess.run(cmd,cwd=folder,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
            artifacts[str(log)]=sha(log);commands.append(dict(name=label+'-'+name,command=cmd,cwd=str(folder),returncode=r.returncode,log=str(log)))
            save(folder/'commands.json',commands)
            assert r.returncode==(1 if negative else 0),(name,r.returncode,log)
            return log.read_text(encoding='utf-8',errors='replace')
        def compile_source(kind,source,private_include=None):
            obj=folder/(kind+'.obj');dep=folder/(kind+'.deps');includes=([private_include] if private_include else [])+[ROOT/'core/src',ROOT/'core/src/simulation',ROOT/'core/src/mcu/lqemu',ROOT/'engine/cpu/include',ROOT/'engine/core/include']
            flags=['-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-cast-function-type','-Wno-misleading-indentation','-Wno-volatile','-Wno-unused-but-set-variable',*['-I'+str(f) for f in includes],'-MD','-MT','lqemu','-MF',dep,'-c',source,'-o',obj] if label=='gcc' else ['/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS',*['/I'+str(f) for f in includes],'/sourceDependencies',dep,'/c',source,'/Fo'+str(obj)]
            if Path(source).suffix=='.c':
                if label=='gcc':flags=['-x','c','-std=c11',*[f for f in flags if f not in ('-std=c++20','-Wno-volatile')]]
                else:flags=['/TC','/std:c11',*[f for f in flags if f not in ('/std:c++20','/EHsc')]]
            if label=='msvc' and kind=='general':flags.insert(1,'/wd4389') # Existing signed/unsigned assertion in the general test.
            run('compile-'+kind,[compiler,*flags])
            files=dependencies(dep.read_bytes(),folder) if label=='gcc' else [source,*map(Path,json.loads(dep.read_text(encoding='utf-8-sig'))['Data']['Includes'])]
            for file in files:closures[str(file.resolve())]=sha(file)
            for file in (obj,dep):artifacts[str(file)]=sha(file)
            return obj
        def link(kind,linked,native_case=False):
            exe=folder/(kind+'.exe')
            flags=[*(['-municode'] if native_case else []),'-static-libgcc','-static-libstdc++',*linked,'-o',exe] if label=='gcc' else ['/nologo',*linked,'/Fe'+str(exe)]
            run('link-'+kind,[compiler,*flags]);artifacts[str(exe)]=sha(exe);return exe
        for kind,source in sources.items():objects[kind]=compile_source(kind,source)
        for kind in sources:
            if kind in ('scheduler','session','service','memorybus','memorycore'):continue
            native_case=kind.startswith('native')
            linked=[objects['scheduler'],objects[kind]]+([objects['session'],objects['service']] if native_case else [])
            if kind in ('memoryguard','nativeborrowed','memoryinputs'):linked += [objects['memorybus'],objects['memorycore']]
            exes[kind]=link(kind,linked,native_case)
        for repeat in range(10):
            body=run('accepted-'+str(repeat),[exes['accepted']]);assert 'scenarios=14 ingressRaces=200 futureTimeAccepted=0' in body
            cases.append(dict(kind='accepted',repeat=repeat,compiler=label))
        for kind in ('accessinterrupt','access','interrupt','poll','frontier','retention','general'):
            run('regression-'+kind,[exes[kind]]);cases.append(dict(kind=kind,compiler=label))
        if a.input_domain:
            body=run('input-domain',[exes['inputdomain']]);assert 'scenarios=33 sourceRaces=200 futureTimeAccepted=0' in body
            cases.append(dict(kind='inputdomain',compiler=label))
        if a.borrowed_access:
            for kind,marker in (('borrowedview','scenarios=6 failedRestoreClosed=1 lifetime=1'),
                                ('memoryguard','privateRead=denied privateWrite=denied preflight=denied aliases=2 acceptedWrite=1 lifetime=1')):
                assert marker in run(kind,[exes[kind]])
                cases.append(dict(kind=kind,compiler=label))
        if a.command_input:
            assert 'scenarios=12 ingressRaces=200 publicationRaces=100' in run('command-input',[exes['commandinput']])
            cases.append(dict(kind='commandinput',compiler=label))
        if a.peripheral_input:
            assert 'scenarios=7 preparationBeforeFence=1 failedPreparationReusable=1 refusedMutation=1 failedRestoreClosed=1 nativeCalls=0 futureTimeAccepted=0' in run('prepared-inputs',[exes['preparedinputs']])
            cases.append(dict(kind='preparedinputs',compiler=label))
        if a.memory_input:
            assert 'scenarios=10 pureQueries=2000 aliases=2 foreignRefused=1 pendingWritesRefused=1 unsupportedUnknown=1' in run('memory-inputs',[exes['memoryinputs']])
            cases.append(dict(kind='memoryinputs',compiler=label))
        if a.owned_memory:
            assert 'Owned memory copy passed: independentInput=1 independentOutput=1 ranges=1 permissions=1 coldForeignRead=1 rawViewsExposed=0' in run('owned-storage',[exes['ownedstorage']])
            cases.append(dict(kind='ownedstorage',compiler=label))
        for hz in (12000000,16000000,168000000):
            for kind,modes in (('nativeaccess',('reader','writer','try','failure','interrupt')),('nativecommit',('commit','reject','throw'))):
                for mode in modes:
                    body=run(kind+'-'+str(hz)+'-'+mode,[exes[kind],provider,descriptor,hz,mode])
                    assert 'RAM=128KiB registers=16 exactClock=1' in body
                    cases.append(dict(kind=kind,compiler=label,hz=hz,mode=mode))
            if a.input_domain:
                for mode in ('closed','change','unknown','stale','missing'):
                    body=run('native-domain-'+str(hz)+'-'+mode,[exes['nativedomain'],provider,descriptor,hz,mode])
                    assert 'RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0' in body
                    cases.append(dict(kind='nativedomain',compiler=label,hz=hz,mode=mode))
            if a.borrowed_access:
                for mode in ('read','write','drain','preflight','restore-fail'):
                    body=run('native-borrowed-'+str(hz)+'-'+mode,[exes['nativeborrowed'],provider,descriptor,hz,mode])
                    assert 'RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 privateReadsExposed=0 privateWrites=0 acceptedWrites=1' in body
                    assert 'restoreAttempts='+str(2 if mode=='restore-fail' else 1) in body
                    cases.append(dict(kind='nativeborrowed',compiler=label,hz=hz,mode=mode))
            if a.cpu_access:
                for mode in ('guard','restore-fail','reentrant'):
                    body=run('native-cpu-access-'+str(hz)+'-'+mode,[exes['nativecpuaccess'],provider,descriptor,hz,mode])
                    assert 'RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0' in body
                    assert 'denied='+str(64 if mode=='restore-fail' else 32) in body
                    assert 'restoreAttempts='+str(2 if mode=='restore-fail' else 1) in body
                    cases.append(dict(kind='nativecpuaccess',compiler=label,hz=hz,mode=mode))
            if a.command_input:
                for mode in ('queued','direct','restore-fail'):
                    body=run('native-command-'+str(hz)+'-'+mode,[exes['nativecommands'],provider,descriptor,hz,mode])
                    assert 'RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 acceptedWrites=1' in body
                    assert 'denied='+str(2 if mode=='restore-fail' else 1) in body
                    assert 'restoreAttempts='+str(2 if mode=='restore-fail' else 1) in body
                    cases.append(dict(kind='nativecommands',compiler=label,hz=hz,mode=mode))
        mutants=[]
        if label=='gcc':
            text=sources['scheduler'].read_text(encoding='utf-8')
            controls={
                'omit-validation':('if (!valid()) { cancelSpeculationPoll(); return false; }','if (valid() && false) { cancelSpeculationPoll(); return false; }',2),
                'omit-participant':('accepted=commit();','accepted=true;',1),
                'allow-future':('if (acceptedNs!=m_nowNs)','if (false && acceptedNs!=m_nowNs)',1)}
            for name,(old,new,count) in controls.items():
                assert text.count(old)==count,(name,text.count(old))
                file=folder/(name+'.cpp');file.write_bytes(text.replace(old,new).encode());artifacts[str(file)]=sha(file)
                obj=compile_source(name,file);exe=link(name,[obj,objects['accepted']])
                body=run('negative-'+name,[exe],negative=True);assert 'accepted commit line' in body
                mutants.append(name)
            if a.input_domain:
                header=ROOT/'core/src/simulation/InputDomain.hpp';original=header.read_text(encoding='utf-8')
                controls={
                    'missing-input-kind':('!result.missingKinds','true'),
                    'omit-input-cancel':('if(const auto poll=ticket.load(std::memory_order_acquire))poll->store(true,std::memory_order_release);','(void)ticket;'),
                    'accept-stale-input':('if(row.acceptedNs!=acceptedNs && (!row.continuous || row.acceptedNs>acceptedNs))','if(false && row.acceptedNs!=acceptedNs && (!row.continuous || row.acceptedNs>acceptedNs))')}
                for name,(old,new) in controls.items():
                    assert original.count(old)==1,(name,original.count(old))
                    directory=folder/name;private=directory/'simulation';private.mkdir(parents=True)
                    for file,text in ((private/'InputDomain.hpp',original.replace(old,new)),
                        (private/'Scheduler.hpp',(ROOT/'core/src/simulation/Scheduler.hpp').read_text(encoding='utf-8')),
                        (private/'Scheduler.cpp',sources['scheduler'].read_text(encoding='utf-8'))):
                        file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
                    changed=compile_source(name,private/'Scheduler.cpp',directory)
                    checks=compile_source(name+'-checks',sources['inputdomain'],directory)
                    exe=link(name,[changed,checks]);body=run('negative-'+name,[exe],negative=True)
                    assert 'input domain line' in body;mutants.append(name)
            if a.borrowed_access:
                text=sources['scheduler'].read_text(encoding='utf-8')
                for name,old,new in (
                    ('omit-borrowed-block','m_borrowedAccessBlocked->store(AcceptedAccessView::Reserved,std::memory_order_release);','m_borrowedAccessBlocked->store(AcceptedAccessView::Accepted,std::memory_order_release);'),
                    ('early-borrowed-open','        rollback();','        m_borrowedAccessBlocked->store(AcceptedAccessView::Accepted,std::memory_order_release);\n        rollback();')):
                    assert text.count(old)==1
                    file=folder/(name+'.cpp');file.write_bytes(text.replace(old,new).encode());artifacts[str(file)]=sha(file)
                    exe=link(name,[compile_source(name,file),objects['borrowedview']])
                    assert 'borrowed access line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
                name='omit-memory-guard';text=sources['memorybus'].read_text(encoding='utf-8')
                assert text.count('    guardAccess(false);')==2 and text.count('    guardAccess(true);')==1
                file=folder/(name+'.cpp');file.write_bytes(text.replace('    guardAccess(false);','').replace('    guardAccess(true);','').encode());artifacts[str(file)]=sha(file)
                exe=link(name,[compile_source(name,file),objects['scheduler'],objects['memoryguard'],objects['memorycore']])
                assert 'memory guard line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
            if a.cpu_access:
                name='omit-cpu-barrier';text=sources['session'].read_text(encoding='utf-8')
                old='if(permit || !view.available())';assert text.count(old)==1
                file=folder/(name+'.cpp');file.write_bytes(text.replace(old,'if(permit)').encode());artifacts[str(file)]=sha(file)
                exe=link(name,[compile_source(name,file),objects['scheduler'],objects['service'],objects['nativecpuaccess']],True)
                assert 'Causal inputs' in run('negative-'+name,[exe,provider,descriptor,12000000,'guard'],negative=True);mutants.append(name)
                name='reuse-retired-permit';directory=folder/name;private=directory/'simulation';private.mkdir(parents=True)
                header=ROOT/'core/src/simulation/AcceptedAccess.hpp';text=header.read_text(encoding='utf-8')
                old='m_active && m_active->load(std::memory_order_acquire)';assert text.count(old)==1
                for file,body in ((private/'AcceptedAccess.hpp',text.replace(old,'true')),
                    (private/'Scheduler.hpp',(ROOT/'core/src/simulation/Scheduler.hpp').read_text(encoding='utf-8'))):
                    file.write_bytes(body.encode());artifacts[str(file)]=sha(file)
                exe=link(name,[objects['scheduler'],compile_source(name,sources['borrowedview'],directory)])
                assert 'borrowed access line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
            if a.command_input:
                controls={
                    'omit-command-ingress':('CommandQueue.hpp','if(m_input && (m_access.retired() || !m_input->invalidate()))','if(m_input && m_access.retired())'),
                    'omit-command-access':('CommandQueue.hpp','if(!live || !m_access.available())','if(!live)'),
                    'publish-applying-commands':('CommandQueue.hpp','if(m_applications || !m_commands.empty())return false;','if(!m_commands.empty())return false;'),
                    'accept-future-interval':('InputDomain.hpp','(!row.continuous || row.acceptedNs>acceptedNs)','!row.continuous')}
                for name,(header,old,new) in controls.items():
                    directory=folder/name;private=directory/'simulation';private.mkdir(parents=True)
                    session=directory/'session';session.mkdir()
                    for source in (ROOT/'core/src/simulation/Scheduler.hpp',sources['scheduler'],ROOT/'core/src/simulation/InputDomain.hpp',ROOT/'core/src/session/CommandQueue.hpp'):
                        text=source.read_text(encoding='utf-8')
                        if source.name==header:
                            assert text.count(old)==1
                            text=text.replace(old,new)
                        file=(session if source.name=='CommandQueue.hpp' else private)/source.name
                        file.write_bytes(text.encode());artifacts[str(file)]=sha(file)
                    obj=compile_source(name,private/'Scheduler.cpp',directory)
                    checks=compile_source(name+'-checks',sources['commandinput'],directory)
                    exe=link(name,[obj,checks]);assert 'command input line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
            if a.peripheral_input:
                text=sources['scheduler'].read_text(encoding='utf-8');old='    if(m_prepareSpeculationInputs)m_prepareSpeculationInputs(m_nowNs);'
                assert text.count(old)==1
                for name,body in (
                    ('omit-input-preparation',text.replace(old,'')),
                    ('late-input-preparation',text.replace(old,'').replace('    m_speculationInputRevision = m_inputDomain.revision();','    m_speculationInputRevision = m_inputDomain.revision();\n'+old))):
                    file=folder/(name+'.cpp');file.write_bytes(body.encode());artifacts[str(file)]=sha(file)
                    exe=link(name,[compile_source(name,file),objects['preparedinputs']])
                    assert 'prepared inputs line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
                name='release-reserved-peripherals';directory=folder/name;header=directory/'mcu/lqemu/CheckedPeripheralAccess.hpp';header.parent.mkdir(parents=True)
                text=(ROOT/'core/src/mcu/lqemu/CheckedPeripheralAccess.hpp').read_text(encoding='utf-8')
                old='if(m_invalidate && !m_access.retired())beforeMutation();';assert text.count(old)==1
                header.write_bytes(text.replace(old,'if(m_invalidate && m_access.retired())beforeMutation();').encode());artifacts[str(header)]=sha(header)
                exe=link(name,[objects['scheduler'],compile_source(name,sources['preparedinputs'],directory)])
                assert 'prepared inputs line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
            if a.memory_input:
                body=sources['memorybus'].read_text(encoding='utf-8')
                for name,old in (('ignore-pending-memory-writes',' && m_writes.empty()'),
                                 ('ignore-memory-owner',' && m_owner==std::this_thread::get_id()'),
                                 ('ignore-memory-guard',' && m_accessGuard')):
                    assert body.count(old)==1
                    file=folder/(name+'.cpp');file.write_bytes(body.replace(old,'').encode('utf-8'))
                    exe=link(name,[compile_source(name,file),objects['memorycore'],objects['memoryinputs']])
                    assert 'memory inputs line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
            if a.owned_memory:
                original=ROOT/'core/src/mcu/CheckedMemoryStorage.hpp';body=original.read_text(encoding='utf-8')
                for name,old,new in (('borrow-owned-storage-input','storage->data()','const_cast<uint8_t*>(bytes.data())'),
                                     ('ignore-owned-read-permission','!(r.access&1) || ','')):
                    assert body.count(old)==1
                    directory=folder/name;header=directory/'mcu/CheckedMemoryStorage.hpp';header.parent.mkdir(parents=True)
                    header.write_bytes(body.replace(old,new).encode('utf-8'))
                    exe=link(name,[objects['scheduler'],compile_source(name,sources['ownedstorage'],directory)])
                    assert 'owned memory line' in run('negative-'+name,[exe],negative=True);mutants.append(name)
        return dict(inputs=compiler_hash,closures=closures,artifacts=artifacts,commands=commands,cases=cases,mutants=mutants)
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.compiler_jobs) as pool:groups=list(pool.map(compiler_group,('gcc','msvc')))
    result=dict(passed=True,inputs=inputs,closures={},artifacts={},commands=[],cases=[],mutants=[])
    for group in groups:
        for field in ('inputs','closures','artifacts'):result[field].update(group[field])
        for field in ('commands','cases','mutants'):result[field].extend(group[field])
    count=114 if a.input_domain else 82;negative=6 if a.input_domain else 3
    if a.borrowed_access:count+=34;negative+=3
    if a.cpu_access:count+=18;negative+=2
    if a.command_input:count+=20;negative+=4
    if a.peripheral_input:count+=2;negative+=3
    if a.memory_input:count+=2;negative+=3
    if a.owned_memory:count+=2;negative+=2
    assert len(result['cases'])==count and len(result['mutants'])==negative
    for field in ('inputs','closures','artifacts'):
        for file,digest in result[field].items():assert sha(file)==digest,file
    for file in set(result['inputs'])|set(result['closures']):
        path=Path(file)
        if path.is_relative_to(ROOT):
            copy=out/'source'/path.relative_to(ROOT);copy.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(path,copy)
    result.update(functionalProcesses=count,negativeControls=negative,acceptedScenarios=280,ingressRaces=4000,
        nativeAccessProcesses=30,nativeCommitProcesses=18,maxConcurrentCompilers=a.compiler_jobs,
        declaredInputWindowsImplemented=a.input_domain,inputDomainProcesses=32 if a.input_domain else 0,
        nativeInputDomainProcesses=30 if a.input_domain else 0,inputDomainScenarios=66 if a.input_domain else 0,
        inputSourceRaces=400 if a.input_domain else 0,
        borrowedMemoryBarrierImplemented=a.borrowed_access,nativeBorrowedMemoryProcesses=30 if a.borrowed_access else 0,
        cpuAccessBarrierImplemented=a.cpu_access,nativeCpuAccessProcesses=18 if a.cpu_access else 0,
        commandInputImplemented=a.command_input,nativeCommandInputProcesses=18 if a.command_input else 0,
        commandInputScenarios=24 if a.command_input else 0,commandIngressRaces=400 if a.command_input else 0,
        commandPublicationRaces=200 if a.command_input else 0,
        peripheralInputsPrepared=a.peripheral_input,preparedInputScenarios=14 if a.peripheral_input else 0,
        memoryControllerInputsPrepared=a.memory_input,memoryInputScenarios=20 if a.memory_input else 0,
        ownedMemoryStorageImplemented=a.owned_memory,ownedMemoryCopyProcesses=2 if a.owned_memory else 0,
        futureTimeAccepted=False,continuousBatchReservationImplemented=False,throughputMeasured=False)
    save(out/'report.json',result);print(json.dumps(dict(passed=True,functionalProcesses=count,negativeControls=negative)))

if __name__=='__main__':main()
