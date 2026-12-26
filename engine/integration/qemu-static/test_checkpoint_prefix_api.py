"""Compile the optional checkpoint prefix ABI and exercise real Core sessions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
from native_packet_sdk import sha,save,environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def once(s,old,new):
    assert s.count(old)==1,old
    return s.replace(old,new)


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('native','active','previous-api','vs','output'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--without-test-hooks',action='store_true',help='Compose only public checkpoint/clock entry points; rebuild ptimer without private diagnostics')
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    base=json.loads(a.native.read_text(encoding='utf-8'));verify(base)
    prior=json.loads(a.active.read_text(encoding='utf-8'));assert prior['passed'] and prior['functionalProcesses']==26
    for group in ('generated','artifacts','closures'):
        for f,h in prior[group].items():assert sha(f)==h,f
    ancestor_file=next(Path(f) for f in prior['inputs'] if f.endswith('report.json') and
        json.loads(Path(f).read_text(encoding='utf-8')).get('functionalProcesses')==20)
    assert sha(ancestor_file)==prior['inputs'][str(ancestor_file)]
    ancestor=json.loads(ancestor_file.read_text(encoding='utf-8'))
    project=Path(__file__).resolve().parents[3];root=a.active.resolve().parent
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.active,ancestor_file,Path(__file__))}
    own={}
    for n in ('arm_checkpoint_api.h','arm_checkpoint_api.inc','arm_checkpoint_engine.inc','arm_checkpoint_owner.h',
              'arm_checkpoint.h','arm_checkpoint.inc','arm_checkpoint_barrier.h','arm_checkpoint_memory.inc','clock_reservation.h','clock_reservation.inc'):
        f=project/'engine/cpu/tcg'/n;inputs[str(f)]=sha(f);own[n]=f.read_text(encoding='utf-8')
    public=project/'engine/cpu/include/lqemu/cpu_checkpoint.h';inputs[str(public)]=sha(public);own['lqemu/cpu_checkpoint.h']=public.read_text(encoding='utf-8')
    definition=project/'engine/cpu/tcg/arm_checked_checkpoint.def';inputs[str(definition)]=sha(definition)
    sources_cpp=[project/'core/src/mcu/lqemu'/n for n in ('CheckedCpuSession.cpp','CheckedCpuService.cpp')]+[project/'engine/tests/core_checked_checkpoint_api.cpp']
    for f in sources_cpp+[project/'core/src/mcu/lqemu/CheckedCpuSession.hpp',project/'core/src/mcu/lqemu/CheckedCpuService.hpp']:
        inputs[str(f)]=sha(f)
    descriptor=next(Path(f).resolve() for f in prior['inputs'] if f.endswith('.lqchip'));inputs[str(descriptor)]=sha(descriptor)
    rsp0=root/'normal/objects.rsp';assert sha(rsp0)==prior['generated'][str(rsp0)]
    initial=shlex.split(rsp0.read_text(encoding='utf-8'))
    engine_obj=next(Path(f) for f in initial if Path(f).name=='arm_engine.c.obj')
    engine_source=engine_obj.with_suffix('');assert sha(engine_source)==ancestor['generated'][str(engine_source)]
    map_obj=next(Path(f) for f in initial if Path(f).name=='arm_map.c.obj')
    map_source=map_obj.with_suffix('');assert sha(map_source)==ancestor['generated'][str(map_source)]
    rows={}
    for row in base['commands']:
        if '-c' not in row['command']:continue
        f=Path(row['command'][row['command'].index('-c')+1]);f=f if f.is_absolute() else (Path(row['cwd'])/f).resolve()
        if f.name in ('clock-composed.c','arm_instance.c','arm_engine.c','arm_map.c','m_helper.c') or (a.without_test_hooks and f.name=='ptimer-composed.c'):rows[f.name]=(f,row)
    assert len(rows)==(6 if a.without_test_hooks else 5)
    source={}
    for n in ('clock-composed.c','arm_instance.c'):
        f=root/'normal'/n;assert sha(f)==prior['generated'][str(f)];source[n]=f.read_text(encoding='utf-8')
    source['arm_engine.c']=engine_source.read_text(encoding='utf-8')
    source['arm_map.c']=map_source.read_text(encoding='utf-8')
    helper_original,helper_row=rows['m_helper.c']
    source['m_helper.c']=helper_original.read_text(encoding='utf-8')
    source['m_helper.c']=once(source['m_helper.c'],'#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "arm_checkpoint_barrier.h"')
    for old,new,count in (
        ('    address_space_stl_le(', '    lq_tcg_arm_checkpoint_before_helper_memory(cs,res.f.phys_addr,4);\n    address_space_stl_le(',1),
        ('    value = address_space_ldl(', '    lq_tcg_arm_checkpoint_before_helper_memory(cs,res.f.phys_addr,4);\n    value = address_space_ldl(',2),
        ('    vector_entry = address_space_ldl(', '    lq_tcg_arm_checkpoint_before_helper_memory(cs,addr,4);\n    vector_entry = address_space_ldl(',1),
        ('    *insn = address_space_lduw_le(', '    lq_tcg_arm_checkpoint_before_helper_memory(cs,res.f.phys_addr,2);\n    *insn = address_space_lduw_le(',1)):
        assert source['m_helper.c'].count(old)==count,old
        source['m_helper.c']=source['m_helper.c'].replace(old,new)
    source['arm_engine.c']=once(source['arm_engine.c'],'#include "arm_checkpoint.h"\n','')
    # Keep all immutable private includes from the preceding composition.
    for f,h in prior['generated'].items():
        path=Path(f)
        if path.parent==root/'normal' and path.suffix in ('.h','.inc') and path.name not in own:
            own[path.name]=path.read_text(encoding='utf-8')
    source['arm_instance.c']+='\n#include "arm_checkpoint_api.inc"\n'
    if a.without_test_hooks:
        source['arm_instance.c']=once(source['arm_instance.c'],'static int active_timer_command(LqTcgArmInstance *,LqClock *,uint64_t *,bool *);\n','')
        source['arm_instance.c']=once(source['arm_instance.c'],'static int checkpoint_test_command(LqTcgArmInstance *,LqClock *,uint64_t *,bool *);\n','')
        source['arm_instance.c']=once(source['arm_instance.c'],
            '    bool handled=false;\n    status=change?0:active_timer_command(instance,out,physical,&handled);\n'
            '    if(!status && !change && !handled)status=checkpoint_test_command(instance,out,physical,&handled);\n'
            '    if(!status && !handled)status=frequency_locked(instance,hz,change,out,physical);',
            '    status=frequency_locked(instance,hz,change,out,physical);')
        for name in ('tcg-arm-checkpoint-hook.inc','tcg-active-systick-hook.inc'):
            source['arm_instance.c']=once(source['arm_instance.c'],'#include "'+name+'"\n','')
            del own[name]
        source['clock-composed.c']=once(source['clock-composed.c'],
            '#define lq_tcg_clock_capture lq_tcg_clock_capture_uninstrumented\n#include "clock_reservation.inc"\n'
            '#undef lq_tcg_clock_capture\n#include "tcg-clock-reservation-hook.inc"',
            '#include "clock_reservation.inc"')
        assert own['clock_capture.inc'].count('lq_tcg_clock_capture_uninstrumented')==2
        own['clock_capture.inc']=own['clock_capture.inc'].replace('lq_tcg_clock_capture_uninstrumented','lq_tcg_clock_capture')
        del own['tcg-clock-reservation-hook.inc']
        ptimer=root/'normal/ptimer-composed.c';assert sha(ptimer)==prior['generated'][str(ptimer)]
        source['ptimer-composed.c']=once(ptimer.read_text(encoding='utf-8'),
            '\nvoid lq_test_ptimer_requeue(ptimer_state *s)\n'
            '{int64_t expiry=timer_expire_time_ns(s->timer);timer_del(s->timer);timer_mod_ns(s->timer,expiry);}\n'
            '\nint64_t lq_test_ptimer_last(ptimer_state *s)\n{return s->last_event;}\n','\n')
        assert not any('LQEMU_TEST_' in body or 'lq_test_ptimer_' in body for body in (*source.values(),*own.values()))
    else:own['arm_checkpoint.h']+='\nvoid lq_test_ptimer_requeue(ptimer_state *);\nint64_t lq_test_ptimer_last(ptimer_state *);\n'
    source['arm_engine.c']=once(source['arm_engine.c'],'#include "arm_instance.h"','#include "arm_instance.h"\n#include "arm_checkpoint_api.h"')
    source['arm_engine.c']=once(source['arm_engine.c'],'IO_ADMISSION_GET,IO_ADMISSION_CONFIG',
        'IO_ADMISSION_GET,IO_ADMISSION_CONFIG,CHECKPOINT_QUERY,CHECKPOINT_BEGIN,CHECKPOINT_RESOLVE,CHECKPOINT_BEGIN_PREFIX,CHECKPOINT_COMMIT_PREFIX')
    source['arm_engine.c']=once(source['arm_engine.c'],'       c->op!=CYCLES &&',
        '       c->op!=CHECKPOINT_QUERY && c->op!=CHECKPOINT_RESOLVE && c->op!=CHECKPOINT_COMMIT_PREFIX && c->op!=CYCLES &&')
    source['arm_engine.c']=once(source['arm_engine.c'],'    case HOLD:',
        '    case CHECKPOINT_QUERY:return lq_tcg_arm_checkpoint_call(in,LQ_ARM_CHECKPOINT_QUERY,NULL,c->buffer);\n'
        '    case CHECKPOINT_BEGIN:return lq_tcg_arm_checkpoint_call(in,LQ_ARM_CHECKPOINT_BEGIN,c->input,c->buffer);\n'
        '    case CHECKPOINT_RESOLVE:return lq_tcg_arm_checkpoint_call(in,LQ_ARM_CHECKPOINT_RESOLVE,c->input,c->buffer);\n'
        '    case CHECKPOINT_BEGIN_PREFIX:return lq_tcg_arm_checkpoint_call(in,LQ_ARM_CHECKPOINT_BEGIN_PREFIX,c->input,c->buffer);\n'
        '    case CHECKPOINT_COMMIT_PREFIX:return lq_tcg_arm_checkpoint_call(in,LQ_ARM_CHECKPOINT_COMMIT_PREFIX,c->input,c->buffer);\n    case HOLD:')
    source['arm_engine.c']+='\n#include "arm_checkpoint_engine.inc"\n'
    old_targets={'clock-composed.c':str(root/'normal/clock-composed.c.obj'),
        'arm_instance.c':str(root/'normal/arm_instance.c.obj'),'arm_engine.c':str(engine_obj),'arm_map.c':str(map_obj)}
    helper_object=Path(helper_row['command'][helper_row['command'].index('-o')+1]).resolve()
    old_targets['m_helper.c']=next(f for f in initial if Path(f).resolve()==helper_object)
    if a.without_test_hooks:old_targets['ptimer-composed.c']=str(root/'normal/ptimer-composed.c.obj')
    assert all(initial.count(f)==1 for f in old_targets.values())
    env=environment(Path(base['sdkRoot']))
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(k)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'
    generated,artifacts,closures,commands={},{},{},[]
    allowed={Path(f).resolve():h for group in ('sourceHashes','externalHashes','dependencyHashes') for f,h in base[group].items()}

    def write(f,s):
        f.parent.mkdir(parents=True,exist_ok=True);f.write_bytes(s.encode('utf-8'));generated[str(f)]=sha(f);allowed[f.resolve()]=sha(f)

    def run(name,cmd,cwd=out,run_env=None,expected=0):
        log=out/(name+'.log');cmd=list(map(str,cmd))
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=run_env or env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(encoding='utf-8',errors='replace')
        assert r.returncode==expected,(name,r.returncode,body[-5000:]);return body

    def build(variant,selected,previous=None):
        folder=out/variant;folder.mkdir();inc=dict(own)
        text=inc['arm_checkpoint_engine.inc']
        if variant=='bad-version':text=once(text,'api={LQ_CPU_CHECKPOINT_API_VERSION,','api={99,')
        elif variant=='bad-size':text=once(text,'sizeof(LqCpuCheckpointApi),','8,')
        elif variant=='bad-flags':text=once(text,'LQ_CPU_CHECKPOINT_EXPERIMENTAL,0,checkpoint_query,checkpoint_begin,','2,0,checkpoint_query,checkpoint_begin,')
        elif variant=='bad-reserved':text=once(text,'LQ_CPU_CHECKPOINT_EXPERIMENTAL,0,checkpoint_query,checkpoint_begin,','LQ_CPU_CHECKPOINT_EXPERIMENTAL,1,checkpoint_query,checkpoint_begin,')
        elif variant=='bad-function':text=once(text,'0,checkpoint_query,checkpoint_begin,','0,(0?checkpoint_query:(int (*)(LqCpu*,LqCpuCheckpointState*))0),checkpoint_begin,')
        elif variant=='prefix-bad-version':text=once(text,'prefix={{LQ_CPU_CHECKPOINT_PREFIX_API_VERSION,','prefix={{99,')
        elif variant=='prefix-bad-size':text=once(text,'sizeof(LqCpuCheckpointPrefixApi),','sizeof(LqCpuCheckpointApi),')
        elif variant=='prefix-bad-flags':text=once(text,'LQ_CPU_CHECKPOINT_EXPERIMENTAL,0,checkpoint_query,checkpoint_begin_prefix,','2,0,checkpoint_query,checkpoint_begin_prefix,')
        elif variant=='prefix-bad-reserved':text=once(text,'LQ_CPU_CHECKPOINT_EXPERIMENTAL,0,checkpoint_query,checkpoint_begin_prefix,','LQ_CPU_CHECKPOINT_EXPERIMENTAL,1,checkpoint_query,checkpoint_begin_prefix,')
        elif variant=='prefix-bad-function':text=once(text,'},checkpoint_commit_prefix};','},(0?checkpoint_commit_prefix:(int (*)(LqCpu*,const LqCpuCheckpointResolution*,LqCpuCheckpointState*))0)};')
        inc['arm_checkpoint_engine.inc']=text
        if variant=='unsafe-multiple':
            inc['arm_checkpoint.inc']=once(inc['arm_checkpoint.inc'],
                'if(!((op&0xe000)==0x6000 || (op&0xf000)==0x5000 || (op&0xf000)==0x8000 || (op&0xf000)==0x9000))return false;',
                'if(false && op)return false;')
        elif variant=='unsafe-alias':
            inc['arm_checkpoint_memory.inc']=once(inc['arm_checkpoint_memory.inc'],
                'if(first>=base?first-base<v->size:base-first<2)return -ENOTSUP;',
                'if(false && (first>=base?first-base<v->size:base-first<2))return -ENOTSUP;')
        elif variant=='unsafe-system':
            inc['arm_checkpoint.inc']=once(inc['arm_checkpoint.inc'],
                '!memcmp(&current,&s->prefix->cpu,sizeof(current))',
                '(memcmp(&current,&s->prefix->cpu,sizeof(current)),true)')
        for n,s in inc.items():write(folder/n,s)
        replacements=dict(previous or {})
        for n in selected:
            original,row=rows[n];f=folder/n;body=source[n]
            if variant=='unsafe-helper' and n=='m_helper.c':
                body,count=re.subn(r'    lq_tcg_arm_checkpoint_before_helper_memory\([^;]+;\n','',body)
                assert count==5
            write(f,body)
            scan=list(row['dependencies']);i=next(i for i,v in enumerate(scan) if Path(v).name==n);scan[i]=str(f)
            scan[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
            deps=dependencies(run('deps-'+variant+'-'+n,scan,row['cwd']).encode(),Path(row['cwd']))
            assert all(d in allowed and sha(d)==allowed[d] for d in deps)
            receipt=out/(variant+'-'+n+'-closure.json');save(receipt,{str(d):sha(d) for d in deps});closures[str(receipt)]=sha(receipt)
            cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(f);cmd[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
            obj=folder/(n+'.obj')
            for flag,value in (('-o',obj),('-MF',folder/(n+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
            run('compile-'+variant+'-'+n,cmd,row['cwd']);artifacts[str(obj)]=sha(obj);replacements[old_targets[n]]=str(obj)
        rsp=folder/'objects.rsp';write(rsp,'\n'.join(shlex.quote(replacements.get(f,f)) for f in initial)+'\n')
        link=list(base['linkCommand']);i=next(i for i,v in enumerate(link) if v.startswith('@'));link[i]='@'+str(rsp)
        i=next(i for i,v in enumerate(link) if v.endswith('.def'));link[i]=str(definition)
        dll=folder/'checkpoint-api.dll';link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        run('link-'+variant,link,base['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);return dll,replacements

    executables={}
    exe=out/'core-gcc.exe'
    run('compile-core-gcc',[Path(base['sdkRoot'])/'bin/g++.exe','-std=c++20','-O2','-Wall','-Wextra','-Werror',
        '-Wno-cast-function-type','-Wno-misleading-indentation','-municode','-static-libgcc','-static-libstdc++',
        '-I'+str(project/'core/src'),'-I'+str(project/'engine/cpu/include'),*sources_cpp,'-o',exe])
    artifacts[str(exe)]=sha(exe);executables['gcc']=exe
    batch=a.vs/'VC/Auxiliary/Build/vcvarsall.bat';assert batch.is_file();inputs[str(batch.resolve())]=sha(batch)
    script=out/'msvc-env.cmd';write(script,'@echo off\ncall "'+str(batch)+'" amd64 >nul\nif errorlevel 1 exit /b %errorlevel%\nset\n')
    result=subprocess.run([str(Path(os.environ['SystemRoot'])/'System32/cmd.exe'),'/d','/c',str(script)],capture_output=True,env=dict(os.environ),timeout=60)
    assert not result.returncode,'MSVC environment setup failed'
    values=dict(line.split('=',1) for line in result.stdout.decode(errors='replace').splitlines() if '=' in line and not line.startswith('='))
    msvc_env=dict(os.environ)
    for key in ('PATH','INCLUDE','LIB','LIBPATH','VCToolsInstallDir','VSINSTALLDIR'):
        value=next((v for k,v in values.items() if k.upper()==key.upper()),None)
        if value is not None:msvc_env[key]=value
    msvc_env['VSLANG']='1033';compiler=Path(msvc_env['VCToolsInstallDir'])/'bin/Hostx64/x64/cl.exe';inputs[str(compiler)]=sha(compiler)
    objects=out/'msvc-objects';objects.mkdir();exe=out/'core-msvc.exe'
    run('compile-core-msvc',[compiler,'/nologo','/std:c++20','/EHsc','/W4','/WX','/O2','/MD',
        '/I'+str(project/'core/src'),'/I'+str(project/'engine/cpu/include'),*sources_cpp,'/Fo'+str(objects)+'\\','/Fe'+str(exe)],run_env=msvc_env)
    artifacts[str(exe)]=sha(exe);executables['msvc']=exe
    dll,replacements=build('normal',list(rows))
    metadata={}
    for label,provider in (('base',base['provider']),('checkpoint',dll)):
        body=run('metadata-'+label,[Path(base['sdkRoot'])/'bin/objdump.exe','-p',provider])
        section=body.split('[Ordinal/Name Pointer] Table',1)[1].split('The Function Table',1)[0]
        metadata[label]=dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$',section,re.M),
            imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)',body))))
    assert len(metadata['checkpoint']['exports'])==205 and metadata['base']['imports']==metadata['checkpoint']['imports']
    assert [r for r in metadata['checkpoint']['exports'] if r[2]!='lq_cpu_checkpoint_api']==metadata['base']['exports']
    assert next(r[1] for r in metadata['checkpoint']['exports'] if r[2]=='lq_cpu_checkpoint_api')=='205'
    if a.without_test_hooks:
        assert not re.search(rb'LQEMU_TEST_[A-Z_]+',dll.read_bytes())
        symbols=run('metadata-public-symbols',[Path(base['sdkRoot'])/'bin/objdump.exe','-t',dll])
        assert not re.search(r'checkpoint_test_|active_timer_command|active_systick_|reservation_test_|lq_test_ptimer_|capture_uninstrumented',symbols)
    observations=[]
    for hz in (12000000,16000000,168000000):
        states=[];rams=[]
        for compiler,exe in executables.items():
            for mode in ('baseline','abort','commit'):
                ram=out/(compiler+'-'+str(hz)+'-'+mode+'.ram')
                body=run('core-'+compiler+'-'+str(hz)+'-'+mode,[exe,dll,descriptor,hz,mode,ram])
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('coreCheckpointState=')))
                assert 'Core checkpoint owner/thread/reentry/generation guards passed' in body and 'quarantined' not in body
                assert 'RCU callbacks drained and thread joined; pending=0' in body
                artifacts[str(ram)]=sha(ram);states.append(state);rams.append(ram.read_bytes())
                observations.append(dict(compiler=compiler,hz=hz,mode=mode,state=state,ramSha256=sha(ram)))
        assert all(s==states[0] for s in states) and all(r==rams[0] for r in rams) and len(rams[0])==128*1024
    for compiler,exe in executables.items():
        run('absent-'+compiler,[exe,base['provider'],descriptor,16000000,'absent',out/'unused.ram'])
    bad=[]
    for variant in ('bad-version','bad-size','bad-flags','bad-reserved','bad-function'):
        candidate,_=build(variant,['arm_engine.c'],replacements)
        for compiler,exe in executables.items():
            body=run('reject-'+variant+'-'+compiler,[exe,candidate,descriptor,16000000,'reject',out/'unused.ram'])
            assert 'Core checkpoint metadata rejected before create' in body and 'quarantined' not in body
            bad.append(dict(variant=variant,compiler=compiler,rejected=True))
    regressions=[]
    for row in prior['commands']:
        if a.without_test_hooks:break  # Their 24 private-hook cases belong only to the diagnostic composition.
        if not row['name'].startswith(('timer-','regression-')):continue
        cmd=list(row['command']);cmd[1]=str(dll)
        if row['name'].startswith('timer-'):cmd[-1]=str(out/('regression-'+row['name']+'.ram'))
        run('regression-'+row['name'],cmd);regressions.append(row['name'])
    assert len(regressions)==(0 if a.without_test_hooks else 24)
    prefix_client=project/'engine/tests/core_checked_checkpoint_prefix.cpp'
    inputs[str(prefix_client)]=sha(prefix_client)
    prefix_executables={}
    for compiler in ('gcc','msvc'):
        cmd=list(next(c['command'] for c in commands if c['name']=='compile-core-'+compiler))
        cmd[cmd.index(str(sources_cpp[-1]))]=str(prefix_client)
        exe=out/('prefix-'+compiler+'.exe')
        if compiler=='gcc':cmd[cmd.index('-o')+1]=str(exe)
        else:
            cmd=[('/Fe'+str(exe)) if v.startswith('/Fe') else v for v in cmd]
        run('compile-prefix-'+compiler,cmd,run_env=msvc_env if compiler=='msvc' else env)
        artifacts[str(exe)]=sha(exe);prefix_executables[compiler]=exe
    prefix_observations=[]
    for hz in (12000000,16000000,168000000):
        for kind in ('plain','it-true','it-false','multi','mixed','sp','system','writable','alias','wide'):
            states=[];rams=[]
            for compiler,exe in prefix_executables.items():
                for mode in ('baseline','candidate'):
                    name='prefix-'+compiler+'-'+str(hz)+'-'+kind+'-'+mode
                    ram=out/(name+'.ram');body=run(name,[exe,dll,descriptor,hz,kind,mode,ram])
                    state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('prefixState=')))
                    assert 'Core prefix RAM/register/clock/MMIO checks passed' in body and 'quarantined' not in body
                    assert 'RCU callbacks drained and thread joined; pending=0' in body
                    states.append(state);rams.append(ram.read_bytes());artifacts[str(ram)]=sha(ram)
                    prefix_observations.append(dict(compiler=compiler,hz=hz,kind=kind,mode=mode,state=state,ramSha256=sha(ram)))
            assert all(s==states[0] for s in states) and all(r==rams[0] for r in rams) and len(rams[0])==128*1024
    ignored_hooks=[]
    if a.without_test_hooks:
        expected=next(row for row in prefix_observations if row['compiler']=='gcc' and row['hz']==16000000 and row['kind']=='plain' and row['mode']=='baseline')
        for hook in ('LQEMU_TEST_ARM_CHECKPOINT','LQEMU_TEST_ACTIVE_SYSTICK','LQEMU_TEST_CLOCK_RESERVATION','LQEMU_TEST_SYSTICK_MAXIMUM'):
            for compiler,exe in prefix_executables.items():
                hostile=dict(env);hostile[hook]='invalid-private-command';name='ignored-'+hook+'-'+compiler;ram=out/(name+'.ram')
                body=run(name,[exe,dll,descriptor,16000000,'plain','baseline',ram],run_env=hostile)
                state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('prefixState=')))
                assert state==expected['state'] and sha(ram)==expected['ramSha256'] and 'RCU callbacks drained and thread joined; pending=0' in body
                artifacts[str(ram)]=sha(ram);ignored_hooks.append(dict(hook=hook,compiler=compiler,stateEqual=True,ramEqual=True))
    prefix_guards=[]
    old_report=a.previous_api.resolve()
    old=json.loads(old_report.read_text());assert old['passed'] and old['functionalProcesses']==54
    old_dll=old_report.parent/'normal/checkpoint-api.dll';assert sha(old_dll)==old['artifacts'][str(old_dll)]
    inputs[str(old_report)]=sha(old_report);inputs[str(old_dll)]=sha(old_dll)
    for compiler,exe in prefix_executables.items():
        for kind,provider in (('exception-transition',dll),('absent-prefix',old_dll)):
            body=run('guard-'+kind+'-'+compiler,[exe,provider,descriptor,16000000,kind,'candidate',out/'unused.ram'])
            assert ('Exception-transition prefix refused without host effects' if kind=='exception-transition' else 'Core prefix absence preserved outputs') in body
            assert 'quarantined' not in body;prefix_guards.append(dict(kind=kind,compiler=compiler))
        for kind in ('stack-host','stack-mixed','vector-host','legacy-stack-host','legacy-stack-mixed','legacy-vector-host'):
            body=run('guard-'+kind+'-'+compiler,[exe,dll,descriptor,16000000,kind,'candidate',out/'unused.ram'])
            assert 'Helper-memory barrier/rollback/RCU checks passed' in body and 'quarantined' not in body
            assert 'RCU callbacks drained and thread joined; pending=0' in body
            prefix_guards.append(dict(kind=kind,compiler=compiler))
    for variant in ('prefix-bad-version','prefix-bad-size','prefix-bad-flags','prefix-bad-reserved','prefix-bad-function'):
        provider,_=build(variant,['arm_engine.c'],replacements)
        for compiler,exe in prefix_executables.items():
            body=run('reject-'+variant+'-'+compiler,[exe,provider,descriptor,16000000,'reject-prefix','candidate',out/'unused.ram'])
            assert 'Core prefix metadata rejected before create' in body and 'quarantined' not in body
            prefix_guards.append(dict(kind=variant,compiler=compiler))
    mutants=[]
    for variant,unit,kind in (('unsafe-multiple','arm_instance.c','mixed'),('unsafe-alias','arm_map.c','alias'),('unsafe-system','arm_instance.c','system')):
        provider,_=build(variant,[unit],replacements)
        for compiler,exe in prefix_executables.items():
            body=run('mutant-'+variant+'-'+compiler,[exe,provider,descriptor,16000000,kind,'candidate',out/'unused.ram'],expected=1)
            assert 'Core checkpoint check' in body and 'action(out)==expected' in body
            mutants.append(dict(variant=variant,compiler=compiler,rejected=True))
    provider,_=build('unsafe-helper',['m_helper.c'],replacements)
    for compiler,exe in prefix_executables.items():
        body=run('mutant-unsafe-helper-'+compiler,[exe,provider,descriptor,16000000,'stack-mixed','candidate',out/'unused.ram'],expected=1)
        assert 'Cortex-M Lockup' in body and 'Core checkpoint check' in body and 'retry<63' in body
        mutants.append(dict(variant='unsafe-helper',compiler=compiler,rejected=True))
    for group in (inputs,generated,artifacts,closures):
        for f,h in group.items():assert sha(f)==h,f
    verify(base)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        observations=observations,prefixObservations=prefix_observations,prefixGuards=prefix_guards,mutants=mutants,metadata=metadata,rejectedTables=bad,regressions=regressions,ignoredHooks=ignored_hooks,functionalProcesses=192 if a.without_test_hooks else 208,
        coreProcesses=18,absentProcesses=2,rejectedTableProcesses=10,regressionProcesses=len(regressions),fullRamEqual=True,
        withoutTestHooks=a.without_test_hooks,nativeUnitsRebuiltNormal=len(rows),nativeObjectsReused=722-len(rows),compilerJobs=1,providerPromoted=False,
        schedulerReservationImplemented=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=192 if a.without_test_hooks else 208,coreCompilers=['gcc','msvc'],exports=205)))


if __name__=='__main__':main()
