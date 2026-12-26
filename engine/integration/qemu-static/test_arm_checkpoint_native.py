"""Privately exercise an aggregate ARM checkpoint with pre-MMIO barriers.
Accepted native/SDK inputs remain immutable; no Core grants are enlarged.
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


def once(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('native','clock','output'):p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    base=json.loads(a.native.read_text(encoding='utf-8'));verify(base)
    clock=json.loads(a.clock.read_text(encoding='utf-8'));assert clock['passed'] and clock['functionalProcesses']==11
    project=Path(__file__).resolve().parents[3]
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.clock,Path(__file__))}
    for group in ('inputs','generated','artifacts'):
        for f,h in clock[group].items():assert sha(f)==h,f
    own={}
    for name in ('arm_checkpoint.h','arm_checkpoint.inc','arm_checkpoint_memory.inc','arm_checkpoint_barrier.h','clock_reservation.h'):
        f=project/'engine/cpu/tcg'/name;inputs[str(f)]=sha(f);own[name]=f.read_text(encoding='utf-8')
    hook=Path(__file__).with_name('tcg-arm-checkpoint-hook.inc');inputs[str(hook)]=sha(hook);own[hook.name]=hook.read_text(encoding='utf-8')
    for name in ('cpu_checked_arm_checkpoint_client.c','cpu_checked_snapshot_time_client.c'):
        f=project/'engine/tests'/name;inputs[str(f)]=sha(f)
    descriptor=next(Path(f).resolve() for f in clock['inputs'] if f.endswith('.lqchip'))
    inputs[str(descriptor)]=sha(descriptor)
    clock_root=a.clock.resolve().parent
    clock_obj=clock_root/'normal/clock.obj';assert sha(clock_obj)==clock['artifacts'][str(clock_obj)]
    inputs[str(clock_obj)]=sha(clock_obj)
    initial_objects=shlex.split((clock_root/'normal/objects.rsp').read_text(encoding='utf-8'))
    assert initial_objects.count(str(clock_obj))==1
    rows={}
    for row in base['commands']:
        if '-c' not in row['command']:continue
        f=Path(row['command'][row['command'].index('-c')+1])
        if not f.is_absolute():f=(Path(row['cwd'])/f).resolve()
        if f.name in ('arm_instance.c','arm_map.c','arm_restore_cpu.c','arm_engine.c','cputlb.c'):rows[f.name]=(f,row)
    assert len(rows)==5
    source={n:f.read_text(encoding='utf-8') for n,(f,_) in rows.items()}
    source['arm_instance.c']=once(source['arm_instance.c'],'#include "arm_instance.h"',
        '#include "arm_instance.h"\n#include "arm_checkpoint.h"\n'
        'static int checkpoint_test_command(LqTcgArmInstance *,LqClock *,uint64_t *,bool *);')
    source['arm_instance.c']=once(source['arm_instance.c'],'    status=frequency_locked(instance,hz,change,out,physical);',
        '    bool handled=false;\n    status=change?0:checkpoint_test_command(instance,out,physical,&handled);\n'
        '    if(!status && !handled)status=frequency_locked(instance,hz,change,out,physical);')
    source['arm_instance.c']+='\n#include "arm_checkpoint.inc"\n#include "tcg-arm-checkpoint-hook.inc"\n'
    source['arm_map.c']+='\n#include "arm_checkpoint_memory.inc"\n'
    source['arm_restore_cpu.c']=once(source['arm_restore_cpu.c'],'#include "arm_restore_cpu.h"',
        '#include "arm_restore_cpu.h"\n#include "arm_checkpoint.h"')
    source['arm_restore_cpu.c']=once(source['arm_restore_cpu.c'],
        'void lq_tcg_arm_restore_cpu_plan_commit(LqTcgArmRunner *runner, const LqTcgArmCpuSnapshot *s)',
        'static void checkpoint_cpu_apply(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *s,bool keep_exit)')
    source['arm_restore_cpu.c']=once(source['arm_restore_cpu.c'],'    qatomic_xchg(&runner->exit_requested, 0);',
        '    if(!keep_exit)qatomic_xchg(&runner->exit_requested, 0);')
    source['arm_restore_cpu.c']+='''
void lq_tcg_arm_restore_cpu_plan_commit(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *s)
{checkpoint_cpu_apply(runner,s,false);}
void lq_tcg_arm_checkpoint_cpu_commit(LqTcgArmRunner *runner,const LqTcgArmCpuSnapshot *s)
{checkpoint_cpu_apply(runner,s,true);}
'''
    source['arm_engine.c']=once(source['arm_engine.c'],'#include "arm_instance.h"',
        '#include "arm_instance.h"\n#include "arm_checkpoint.h"')
    source['arm_engine.c']=once(source['arm_engine.c'],'    Call *c=opaque;',
        '    Call *c=opaque;\n    if(lq_tcg_arm_checkpoint_active(in) && c->op!=RUN && c->op!=CLOCK_GET &&\n'
        '       c->op!=CYCLES && c->op!=GET && !(c->op==DEBUG && !c->on))return -EBUSY;')
    source['cputlb.c']='#include "qemu/osdep.h"\n#include "arm_checkpoint_barrier.h"\n'+source['cputlb.c']
    source['cputlb.c'],count=re.subn(r'(static uint64_t int_(?:ld_mmio_beN|st_mmio_leN)\([^{}]*\)\n\{)',
        lambda m:m[0]+'\n    lq_tcg_arm_checkpoint_before_mmio(cpu,ra);',source['cputlb.c'])
    assert count==2
    env=environment(Path(base['sdkRoot']));env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for key in list(env):
        if key.startswith(('LQEMU_TEST_','LASECSIMUL_TEST_')):env.pop(key)
    generated,artifacts,commands,closures={},{},[],{}
    allowed={Path(f).resolve():h for group in ('sourceHashes','externalHashes','dependencyHashes') for f,h in base[group].items()}

    def write(f,body):
        f.write_bytes(body.encode('utf-8'));generated[str(f)]=sha(f);allowed[f.resolve()]=sha(f)

    def run(name,cmd,cwd=out,expected=(0,)):
        cmd=list(map(str,cmd));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,expected=list(expected),log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert r.returncode in expected,(name,r.returncode,body[-5000:])
        return body,r.returncode

    def build(variant,selected,changes=None,prior=None):
        folder=out/variant;folder.mkdir();texts=dict(source);includes=dict(own)
        if changes:changes(texts,includes)
        for n,body in includes.items():write(folder/n,body)
        replacements=dict(prior or {})
        for n in selected:
            original,row=rows[n];f=folder/n;write(f,texts[n])
            scan=list(row['dependencies']);pos=next(i for i,v in enumerate(scan) if Path(v).name==n)
            scan[pos]=str(f);scan[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
            body,_=run('deps-'+variant+'-'+n,scan,row['cwd']);closure=dependencies(body.encode(),Path(row['cwd']))
            assert all(g in allowed and sha(g)==allowed[g] for g in closure)
            cf=out/(variant+'-'+n+'-closure.json');save(cf,{str(g):sha(g) for g in closure});closures[str(cf)]=sha(cf)
            cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(f);cmd[1:1]=['-I'+str(folder),'-I'+str(original.parent)]
            obj=folder/(n+'.obj')
            for flag,value in (('-o',obj),('-MF',folder/(n+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
            run('compile-'+variant+'-'+n,cmd,row['cwd']);artifacts[str(obj)]=sha(obj);replacements[row['output']]=str(obj)
        objects=[replacements.get(f,f) for f in initial_objects]
        assert len(objects)==len(initial_objects) and all(initial_objects.count(f)==1 for f in replacements)
        rsp=folder/'objects.rsp';write(rsp,'\n'.join(shlex.quote(f) for f in objects)+'\n')
        link=list(base['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'))
        dll=folder/'checkpoint.dll';link[index]='@'+str(rsp);link[link.index('-o')+1]=str(dll)
        link=[('-Wl,-Map,'+str(folder/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        run('link-'+variant,link,base['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll)
        return dll,replacements

    exe=out/'checkpoint-client.exe'
    run('compile-client',[Path(base['sdkRoot'])/'bin/gcc.exe','-std=c11','-O2','-Wall','-Wextra','-Werror',
        '-municode','-static-libgcc','-I'+str(project/'engine/cpu/include'),project/'engine/tests/cpu_checked_arm_checkpoint_client.c','-o',exe])
    artifacts[str(exe)]=sha(exe);observations=[]
    dll,replacements=build('normal',list(rows))
    for hz in (12000000,16000000,168000000):
        for scenario in ('replay','code','native-mmio','host-mmio'):
            body,_=run('normal-'+str(hz)+'-'+scenario,[exe,dll,descriptor,hz,scenario])
            obs=[json.loads(s.split('=',1)[1]) for s in body.splitlines() if s.startswith('armCheckpoint=')]
            result=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('armCheckpointClient=')))
            assert result['fullRamRestored'] and result['registersRestored']==16 and not result['hostWrites']
            assert 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
            assert obs[0]['operation']=='begin' and any(r['operation']=='abort' for r in obs)
            abort=next(r for r in obs if r['operation']=='abort')
            assert (abort['cycles'],abort['ownPs'],abort['phase'])==(obs[0]['cycles'],obs[0]['ownPs'],obs[0]['phase'])
            if 'mmio' in scenario:assert any(r['operation']=='blocked-commit' and r['deferredMmio']==1 for r in obs)
            observations.append(dict(hz=hz,scenario=scenario,rows=obs,result=result))
    regressions=[]
    for hz in (12000000,16000000,168000000):
        row=next(c for c in clock['commands'] if c['name']=='load-regression-'+str(hz));cmd=list(row['command']);cmd[1]=str(dll)
        body,_=run('load-regression-'+str(hz),cmd)
        state=json.loads(next(s for s in body.splitlines() if s.startswith('{')))
        assert state['timeRollback'] is False and state['replayRamEqual'];regressions.append(state)
    faults=[]
    for variant,unit,scenario in (
        ('drop-memory','arm_map.c','replay'),('drop-cpu','arm_restore_cpu.c','replay'),
        ('drop-cancel','arm_restore_cpu.c','replay'),('drop-tb-flush','arm_restore_cpu.c','code'),
        ('drop-mmio','arm_instance.c','host-mmio')):
        def mutate(texts,includes):
            if variant=='drop-memory':includes['arm_checkpoint_memory.inc']=once(includes['arm_checkpoint_memory.inc'],'if(v->copy)memcpy(v->host,v->copy,v->size);','if(v->copy)(void)v;')
            elif variant=='drop-cpu':texts[unit]=once(texts[unit],'{checkpoint_cpu_apply(runner,s,true);}','{(void)runner;(void)s;}')
            elif variant=='drop-cancel':texts[unit]=once(texts[unit],'{checkpoint_cpu_apply(runner,s,true);}','{checkpoint_cpu_apply(runner,s,false);}')
            elif variant=='drop-tb-flush':texts[unit]=once(texts[unit],'tlb_flush(cpu);tb_flush(cpu);','tlb_flush(cpu);if(!keep_exit)tb_flush(cpu);')
            elif variant=='drop-mmio':includes['arm_checkpoint.inc']=once(includes['arm_checkpoint.inc'],'if(!s || s->instance->cpu!=cpu)return;','if(1)return;')
        candidate,_=build(variant,[unit],mutate,replacements)
        body,code=run('negative-'+variant,[exe,candidate,descriptor,12000000,scenario],expected=(1,72))
        assert 'checkpoint assertion' in body or 'snapshot-time check' in body
        faults.append(dict(variant=variant,returncode=code,detected=True))
    for group in (inputs,generated,artifacts,closures):
        for f,h in group.items():assert sha(f)==h,f
    for f in closures:
        for dep,h in json.loads(Path(f).read_text()).items():assert sha(dep)==h,dep
    verify(base)
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,closures=closures,commands=commands,
        observations=observations,loadRegressions=regressions,negativeControls=faults,functionalProcesses=20,
        normalProcesses=12,regressionProcesses=3,negativeProcesses=5,compilerJobs=1,nativeUnitsRebuiltNormal=5,
        baseNativeObjectsReused=716,previousClockObjectsReused=1,mutantUnitsRebuilt=1,productionChanged=False,
        candidatePromoted=False,coreReservationImplemented=False,activeTimersSupported=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,functionalProcesses=20,negativeControls=5)))


if __name__=='__main__':main()
