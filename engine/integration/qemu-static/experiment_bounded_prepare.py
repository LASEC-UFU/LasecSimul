"""Privately measure one-unit icount preparation without dropping deadlines.
No accepted binary, source, SDK or composition is modified.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shlex
import statistics
import subprocess
from native_packet_sdk import sha, save, environment
from prepare_provider_resources import dependencies
from test_context_retirement import verify


def replace(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','benchmark','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args()
    base=json.loads(a.native.read_text(encoding='utf-8'))
    bench=json.loads(a.benchmark.read_text(encoding='utf-8'))
    verify(base)
    assert bench['passed'] and len(base['objectHashes'])==722
    out=a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.benchmark,Path(__file__))}
    generated,artifacts,commands={},{},[]
    rows={}
    for row in base['commands']:
        if '-c' not in row['command']:continue
        f=Path(row['command'][row['command'].index('-c')+1])
        if not f.is_absolute():f=(Path(row['cwd'])/f).resolve()
        if f.name in ('arm_slice.c','clock-composed.c','tcg-accel-ops-icount.c'):
            rows[f.name]=(f,row)
    assert len(rows)==3
    texts={n:f.read_text(encoding='utf-8') for n,(f,_) in rows.items()}
    rational=Path(next(f for f in base['sourceHashes'] if f.endswith('lqemu-rational-clock.inc')))
    texts['lqemu-rational-clock.inc']=rational.read_text(encoding='utf-8')
    texts['lqemu-rational-clock.inc']=replace(texts['lqemu-rational-clock.inc'],
        'static int64_t lq_icount_cpu_budget(CPUState *cpu, int64_t deadline_ns)',
        'static int64_t lq_icount_cpu_budget(CPUState *cpu, int64_t deadline_ns, uint64_t cap)')
    texts['lqemu-rational-clock.inc']=replace(texts['lqemu-rational-clock.inc'],
        '    uint64_t cycles = lq_clock_cycles_to(&own, until);',
        '''    /* Same validated integer deadline and ceil-cycle rule. For cap=1,
     * only zero versus nonzero matters; retain the general path otherwise. */
    bool valid_clock=own.now_ps>=0 && own.now_ps<LQ_TIME_NEVER && own.hz &&
        own.hz<=own.period_num && own.period_num<=UINT64_C(1000000000000000) && own.phase<own.hz;
    uint64_t cycles=cap==1 && valid_clock ? (uint64_t)(until>own.now_ps && until!=LQ_TIME_NEVER) :
        lq_clock_cycles_to(&own,until);
    if(cycles>cap)cycles=cap;''')
    texts['clock-composed.c']=replace(texts['clock-composed.c'],
        'if (lq_icount_enabled()) return lq_icount_cpu_budget(cpu, deadline_ns);',
        'if (lq_icount_enabled()) return lq_icount_cpu_budget(cpu, deadline_ns, UINT64_MAX);')
    texts['clock-composed.c']+='''
int64_t lq_icount_cpu_budget_capped(CPUState *,int64_t,uint64_t);
int64_t lq_icount_cpu_budget_capped(CPUState *cpu,int64_t deadline_ns,uint64_t cap)
{
    if(lq_icount_enabled())return lq_icount_cpu_budget(cpu,deadline_ns,cap);
    int64_t budget=icount_cpu_budget(cpu,deadline_ns);
    return budget>=0 && (uint64_t)budget>cap?(int64_t)cap:budget;
}
'''
    texts['tcg-accel-ops-icount.c']=replace(texts['tcg-accel-ops-icount.c'],
        'void icount_prepare_for_run(CPUState *cpu, int64_t cpu_budget)',
        '''int64_t lq_icount_cpu_budget_capped(CPUState *,int64_t,uint64_t);
void lq_icount_prepare_one(CPUState *cpu);
static void prepare_for_run(CPUState *cpu,int64_t cpu_budget,bool capped)''')
    texts['tcg-accel-ops-icount.c']=replace(texts['tcg-accel-ops-icount.c'],
        ': icount_cpu_budget(cpu, icount_get_deadline_ns());',
        ''': capped?lq_icount_cpu_budget_capped(cpu,icount_get_deadline_ns(),cpu_budget):
                                                                  icount_cpu_budget(cpu,icount_get_deadline_ns());''')
    texts['tcg-accel-ops-icount.c']+='''
void icount_prepare_for_run(CPUState *cpu,int64_t cpu_budget)
{prepare_for_run(cpu,cpu_budget,false);}
void lq_icount_prepare_one(CPUState *cpu)
{prepare_for_run(cpu,1,true);}
'''
    texts['arm_slice.c']=replace(texts['arm_slice.c'],'int lq_tcg_arm_run_slice(',
        'void lq_icount_prepare_one(CPUState *cpu);\n\nint lq_tcg_arm_run_slice(')
    texts['arm_slice.c']=replace(texts['arm_slice.c'],
        '    icount_prepare_for_run(cpu, INT64_MAX);',
        '    if(limit==1)lq_icount_prepare_one(cpu);else icount_prepare_for_run(cpu,INT64_MAX);')
    for n,s in texts.items():
        file=out/n
        file.write_bytes(s.encode('utf-8'))
        generated[str(file)]=sha(file)
    env=environment(Path(base['sdkRoot']))

    def run(name,cmd,cwd=out,expected=0):
        cmd=list(map(str,cmd))
        log=out/(name+'.log')
        with log.open('wb') as stream:
            result=subprocess.run(cmd,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=result.returncode,
            expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands)
        assert result.returncode==expected,(name,log.read_text(errors='replace')[-4000:])
        return log.read_text(encoding='utf-8',errors='replace')

    replacements={}
    allowed={Path(f).resolve():h for group in ('sourceHashes','externalHashes','dependencyHashes') for f,h in base[group].items()}
    allowed.update({Path(f).resolve():h for f,h in generated.items()})
    for n,(f,row) in rows.items():
        source=out/n
        scan=list(row['dependencies'])
        position=next(i for i,v in enumerate(scan) if Path(v).name==n)
        scan[position]=str(source)
        scan[1:1]=['-I'+str(out),'-I'+str(f.parent)]
        closure=dependencies(run('deps-'+f.stem,scan,row['cwd']).encode(),Path(row['cwd']))
        assert all(g in allowed and sha(g)==allowed[g] for g in closure)
        save(out/(f.stem+'-closure.json'),{str(g):sha(g) for g in closure})
        cmd=list(row['command'])
        cmd[cmd.index('-c')+1]=str(source)
        cmd[1:1]=['-I'+str(out),'-I'+str(f.parent)]
        obj=out/(f.stem+'.obj')
        for flag,value in (('-o',obj),('-MF',out/(f.stem+'.d')),('-MQ',obj)):
            cmd[cmd.index(flag)+1]=str(value)
        run('compile-'+f.stem,cmd,row['cwd'])
        replacements[row['output']]=str(obj)
        artifacts[str(obj)]=sha(obj)
    link=list(base['linkCommand'])
    index=next(i for i,v in enumerate(link) if v.startswith('@'))
    objects=shlex.split(Path(link[index][1:]).read_text(encoding='utf-8'))
    assert all(objects.count(f)==1 for f in replacements)
    rsp=out/'objects.rsp'
    rsp.write_bytes(('\n'.join(shlex.quote(replacements.get(v,v)) for v in objects)+'\n').encode())
    generated[str(rsp)]=sha(rsp)
    dll=out/'bounded-prepare.dll'
    link[index]='@'+str(rsp)
    link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
    run('link',link,base['commands'][0]['cwd'])
    artifacts[str(dll)]=sha(dll)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',
        LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1',LASECSIMUL_LQEMU_DISCRETE_ADMISSION='0')
    template=next(r['command'] for r in bench['commands'] if r['name']=='perf-0-exclusive-candidate')
    executable=Path(template[0])
    assert sha(executable)==bench['artifacts'][str(executable)]
    for f in (executable,*map(Path,template[2:4])):
        inputs[str(f.resolve())]=sha(f)
    broken=next(r['command'][3] for r in bench['commands'] if r['name']=='negative-candidate-exclusive')
    inputs[str(Path(broken).resolve())]=sha(broken)
    for f in template[2:4]:
        assert sha(f)==bench['protected'][str(Path(f).resolve())]
    state_records=[]
    for label,provider in (('reference',base['provider']),('bounded',dll)):
        for backend in ('exclusive','service'):
            cmd=[executable,provider,*template[2:10],backend]
            negative=list(cmd)
            negative[3]=broken
            body=run('negative-'+label+'-'+backend,negative,expected=1)
            assert 'before==warmup/(1000000000/hz)-1' in body
            state=out/(label+'-'+backend+'-state.json')
            run('state-'+label+'-'+backend,[*cmd,state])
            state_records.append(json.loads(state.read_text(encoding='utf-8')))
            artifacts[str(state)]=sha(state)
    assert all(s==state_records[0] for s in state_records)
    plan=out/'power-before.txt'
    plan.write_text(run('power-before',[str(Path(os.environ['SystemRoot'])/'System32/powercfg.exe'),'/getactivescheme']),encoding='utf-8')
    measurements=[]
    for pair in range(14):
        for backend in (('exclusive','service') if pair%2==0 else ('service','exclusive')):
            for label in (('reference','bounded') if pair%2==0 else ('bounded','reference')):
                provider=base['provider'] if label=='reference' else dll
                body=run(f'perf-{pair}-{backend}-{label}',[executable,provider,*template[2:10],backend])
                result=json.loads(next(s.split('=',1)[1] for s in body.splitlines() if s.startswith('checkedIrqBench=')))
                assert result['passed'] and result['interrupts']==10000 and result['affinityRestored'] and result['shutdownCompleted']
                assert not result['profileEnabled'] and not result['stateSnapshot']
                measurements.append(dict(pair=pair,variant=label,backendName=backend,**result))
                save(out/'performance.json',measurements)
    after=run('power-after',[str(Path(os.environ['SystemRoot'])/'System32/powercfg.exe'),'/getactivescheme'])
    assert plan.read_text(encoding='utf-8')==after
    stats={}
    for backend in ('exclusive','service'):
        ratios=[next(r['achievedFactor'] for r in measurements if r['pair']==p and r['backendName']==backend and r['variant']=='bounded')/
            next(r['achievedFactor'] for r in measurements if r['pair']==p and r['backendName']==backend and r['variant']=='reference') for p in range(14)]
        stats[backend]=dict(medianPairedRatio=statistics.median(ratios),fasterPairs=sum(v>1 for v in ratios),ratios=ratios,
            blocks={str(block):{v:statistics.median(r['achievedFactor'] for r in measurements if r['backendName']==backend and r['pair']//7==block and r['variant']==v) for v in ('reference','bounded')} for block in (0,1)})
    verify(base)
    for group in (inputs,generated,artifacts):
        for f,h in group.items():assert sha(f)==h,f
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,
        measurements=measurements,statistics=stats,nativeUnitsRebuilt=3,nativeUnitsReused=719,negativeControls=4,ramEqual=True,
        compilationDuringMeasurement=False,profileEnabled=False,ownerAffinityRestored=True,powerPlanUnchanged=True,
        productionChanged=False,grantsChanged=False,publicAbiChanged=False,fullNativeRebuild=False,fullCorpusPassed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=stats)))


if __name__=='__main__':
    main()
