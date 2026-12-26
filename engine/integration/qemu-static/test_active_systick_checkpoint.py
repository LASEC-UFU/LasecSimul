"""Timer-bounded private ARM checkpoint, with FIFO witness and full RAM replay.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
from native_packet_sdk import sha, save, environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def once(s,old,new):
    assert s.count(old)==1,old
    return s.replace(old,new)


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('native','checkpoint','clock','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    base=json.loads(a.native.read_text(encoding='utf-8'));verify(base)
    prior=json.loads(a.checkpoint.read_text(encoding='utf-8'));clock=json.loads(a.clock.read_text(encoding='utf-8'))
    assert prior['passed'] and clock['passed']
    for previous in (prior,clock):
        # Their canonical checkout inputs may intentionally have advanced.
        # Reused generated sources/closures/objects remain immutable receipts.
        for group in ('generated','artifacts','closures'):
            for f,h in previous.get(group,{}).items():assert sha(f)==h,f
    project=Path(__file__).resolve().parents[3]
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.checkpoint,a.clock,Path(__file__))}
    own={}
    for n in ('clock_reservation.h','clock_reservation.inc','arm_checkpoint.h','arm_checkpoint.inc','arm_checkpoint_ptimer.inc'):
        f=project/'engine/cpu/tcg'/n;inputs[str(f)]=sha(f);own[n]=f.read_text(encoding='utf-8')
    hook=Path(__file__).with_name('tcg-active-systick-hook.inc');inputs[str(hook)]=sha(hook);own[hook.name]=hook.read_text(encoding='utf-8')
    for n in ('cpu_checked_active_systick_client.c','cpu_checked_snapshot_time_client.c'):
        f=project/'engine/tests'/n;inputs[str(f)]=sha(f)
    previous_root=a.checkpoint.resolve().parent;clock_root=a.clock.resolve().parent
    descriptor=next(Path(f).resolve() for f in prior['inputs'] if f.endswith('.lqchip'))
    assert sha(descriptor)==prior['inputs'][str(descriptor)];inputs[str(descriptor)]=sha(descriptor)
    rsp0=previous_root/'normal/objects.rsp';assert sha(rsp0)==prior['generated'][str(rsp0)]
    initial=shlex.split(rsp0.read_text(encoding='utf-8'))
    rows={}
    for row in base['commands']:
        if '-c' not in row['command']:continue
        f=Path(row['command'][row['command'].index('-c')+1]);f=f if f.is_absolute() else (Path(row['cwd'])/f).resolve()
        if f.name in ('arm_instance.c','clock-composed.c','ptimer-composed.c'):rows[f.name]=(f,row)
    assert len(rows)==3
    source={}
    f=previous_root/'normal/arm_instance.c';assert sha(f)==prior['generated'][str(f)]
    source['arm_instance.c']=f.read_text(encoding='utf-8')
    for n in ('arm_checkpoint_memory.inc','arm_checkpoint_barrier.h','tcg-arm-checkpoint-hook.inc'):
        f=previous_root/'normal'/n;assert sha(f)==prior['generated'][str(f)];own[n]=f.read_text(encoding='utf-8')
    source['arm_instance.c']=once(source['arm_instance.c'],'static int checkpoint_test_command(',
        'static int active_timer_command(LqTcgArmInstance *,LqClock *,uint64_t *,bool *);\nstatic int checkpoint_test_command(')
    source['arm_instance.c']=once(source['arm_instance.c'],'    status=change?0:checkpoint_test_command(instance,out,physical,&handled);',
        '    status=change?0:active_timer_command(instance,out,physical,&handled);\n'
        '    if(!status && !change && !handled)status=checkpoint_test_command(instance,out,physical,&handled);')
    source['arm_instance.c']=once(source['arm_instance.c'],
        '    if (!instance || instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;\n    if(!(instance->admission.flags&LQ_CPU_IO_ADMISSION_ENABLED))',
        '    if (!instance || instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;\n'
        '    uint64_t allowed;int reservation_status=lq_tcg_arm_checkpoint_allowance(instance,limit,&allowed);\n'
        '    if(reservation_status)return reservation_status;limit=allowed;\n'
        '    if(!(instance->admission.flags&LQ_CPU_IO_ADMISSION_ENABLED))')
    source['arm_instance.c']+='\n#include "tcg-active-systick-hook.inc"\n'
    f=clock_root/'normal/clock-composed.c';assert sha(f)==clock['generated'][str(f)]
    source['clock-composed.c']=f.read_text(encoding='utf-8')
    for name in ('clock_capture.inc','clock_restore.inc','tcg-clock-reservation-hook.inc'):
        f=clock_root/'normal'/name;assert sha(f)==clock['generated'][str(f)];own[name]=f.read_text(encoding='utf-8')
    for include in re.findall(r'#include "([^"]*clock_(?:capture|restore)\.inc)"',source['clock-composed.c']):
        source['clock-composed.c']=once(source['clock-composed.c'],include,Path(include).name)
    source['ptimer-composed.c']=rows['ptimer-composed.c'][0].read_text(encoding='utf-8')+'\n#include "arm_checkpoint_ptimer.inc"\n'
    # Test-only requeue operation, used only by a mutant at abort.
    own['arm_checkpoint.h']+='\nvoid lq_test_ptimer_requeue(ptimer_state *);\nint64_t lq_test_ptimer_last(ptimer_state *);\n'
    source['ptimer-composed.c']+='\nvoid lq_test_ptimer_requeue(ptimer_state *s)\n{int64_t expiry=timer_expire_time_ns(s->timer);timer_del(s->timer);timer_mod_ns(s->timer,expiry);}\n'
    source['ptimer-composed.c']+='\nint64_t lq_test_ptimer_last(ptimer_state *s)\n{return s->last_event;}\n'
    old_targets={'arm_instance.c':str(previous_root/'normal/arm_instance.c.obj'),
        'clock-composed.c':str(clock_root/'normal/clock.obj'),'ptimer-composed.c':rows['ptimer-composed.c'][1]['output']}
    assert all(initial.count(v)==1 for v in old_targets.values())
    generated,artifacts,closures,commands={},{},{},[]
    allowed={Path(f).resolve():h for group in ('sourceHashes','externalHashes','dependencyHashes') for f,h in base[group].items()}
    env=environment(Path(base['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK']='rational'

    def write(f,text):
        f.write_bytes(text.encode('utf-8'));generated[str(f)]=sha(f);allowed[f.resolve()]=sha(f)

    def run(name,cmd,cwd=out,expected=(0,)):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,expected=list(expected),log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(encoding='utf-8',errors='replace')
        assert r.returncode in expected,(name,r.returncode,body[-5000:]);return body,r.returncode

    def build(variant,selected,previous=None):
        folder=out/variant;folder.mkdir();inc=dict(own);texts=dict(source)
        if variant=='requeue':
            inc['arm_checkpoint.inc']=once(inc['arm_checkpoint.inc'],'    if(!commit){',
                '    if(!commit){\n        lq_test_ptimer_requeue(system->systick[M_REG_NS].ptimer);')
        if variant=='drop-edge-cycle':
            inc['clock_reservation.inc']=once(inc['clock_reservation.inc'],'maximum=lq_clock_cycles_to(&saved.own,edge);',
                'maximum=lq_clock_cycles_to(&saved.own,edge)-1;')
        for n,text in inc.items():write(folder/n,text)
        replacement=dict(previous or {})
        for n in selected:
            f=folder/n;write(f,texts[n]);original,row=rows[n]
            scan=list(row['dependencies']);index=next(i for i,v in enumerate(scan) if Path(v).name==n);scan[index]=str(f)
            scan[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
            body,_=run('deps-'+variant+'-'+n,scan,row['cwd']);deps=dependencies(body.encode(),Path(row['cwd']))
            assert all(d in allowed and sha(d)==allowed[d] for d in deps)
            receipt=out/(variant+'-'+n+'-closure.json');save(receipt,{str(d):sha(d) for d in deps});closures[str(receipt)]=sha(receipt)
            cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(f);cmd[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
            obj=folder/(n+'.obj')
            for flag,value in (('-o',obj),('-MF',folder/(n+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
            run('compile-'+variant+'-'+n,cmd,row['cwd']);artifacts[str(obj)]=sha(obj);replacement[old_targets[n]]=str(obj)
        rsp=folder/'objects.rsp';write(rsp,'\n'.join(shlex.quote(replacement.get(f,f)) for f in initial)+'\n')
        link=list(base['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'))
        dll=folder/'active-systick.dll';link[index]='@'+str(rsp);link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        run('link-'+variant,link,base['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll);return dll,replacement

    exe=out/'active-systick.exe'
    run('compile-client',[Path(base['sdkRoot'])/'bin/gcc.exe','-std=c11','-O2','-Wall','-Wextra','-Werror','-municode','-static-libgcc',
        '-I'+str(project/'engine/cpu/include'),project/'engine/tests/cpu_checked_active_systick_client.c','-o',exe])
    artifacts[str(exe)]=sha(exe);dll,replacement=build('normal',list(rows));observations=[]
    for hz in (12000000,16000000,168000000):
        states=[];rams=[]
        for mode in ('baseline','abort','commit'):
            ram=out/(str(hz)+'-'+mode+'.ram')
            body,_=run('timer-'+str(hz)+'-'+mode,[exe,dll,descriptor,hz,mode,ram])
            rows_out=[json.loads(s.split('=',1)[1]) for s in body.splitlines() if s.startswith('activeSysTick=')]
            state=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('activeSysTickState=')))
            assert rows_out[-1]['witnessCalls']==rows_out[-1]['ordered']==1
            assert 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
            artifacts[str(ram)]=sha(ram);states.append(state);rams.append(ram.read_bytes())
            observations.append(dict(hz=hz,mode=mode,state=state,rows=rows_out,ramSha256=sha(ram)))
        assert states[0]==states[1]==states[2] and rams[0]==rams[1]==rams[2] and len(rams[0])==128*1024
    regressions=[]
    for row in prior['commands']:
        if not row['name'].startswith(('normal-','load-regression-')):continue
        cmd=list(row['command']);cmd[1]=str(dll)
        run('regression-'+row['name'],cmd);regressions.append(row['name'])
    assert len(regressions)==15
    faults=[]
    for variant,unit,mode in (('requeue','arm_instance.c','abort'),('drop-edge-cycle','clock-composed.c','commit')):
        mutant,_=build(variant,[unit],replacement)
        body,code=run('negative-'+variant,[exe,mutant,descriptor,12000000,mode,out/(variant+'.ram')],expected=(1,73))
        assert 'active SysTick assertion' in body or 'snapshot-time check' in body
        faults.append(dict(variant=variant,returncode=code,detected=True))
    for group in (inputs,generated,artifacts,closures):
        for f,h in group.items():assert sha(f)==h,f
    for f in closures:
        for d,h in json.loads(Path(f).read_text()).items():assert sha(d)==h,d
    verify(base)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        observations=observations,regressions=regressions,negativeControls=faults,functionalProcesses=26,activeTimerProcesses=9,
        regressionProcesses=15,negativeProcesses=2,fullRamEqual=True,nativeUnitsRebuiltNormal=3,nativeObjectsReused=719,
        compilerJobs=1,productionChanged=False,candidatePromoted=False,coreReservationImplemented=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=26,fullRamEqual=True,negativeControls=2)))


if __name__=='__main__':main()
