"""Privately coalesce ARM slice finalization/publication under the existing BQL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shlex
import statistics
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def replace(text,old,new):
    assert text.count(old)==1,old
    return text.replace(old,new)


def candidate_sources():
    result={n:(ROOT/'engine/cpu/tcg'/n).read_text(encoding='utf-8') for n in
        ('arm_slice.c','arm_slice.h','arm_instance.c','arm_instance.h','arm_engine.c')}
    text=result['arm_slice.c']
    text=replace(text,'int lq_tcg_arm_run_slice(LqTcgArmRunner *runner, uint64_t limit,\n                         int (*execute)(CPUState *), LqTcgArmRunResult *output)',
        '''typedef struct LqSliceCompletion {
    LqTcgArmCompletion complete;
    void *opaque;
    bool closed;
} LqSliceCompletion;
static void slice_complete(void *opaque,CPUState *cpu,const LqRunResult *run,int status)
{
    LqSliceCompletion *completion=opaque;
    g_assert(bql_locked() && !completion->closed);
    /* Preserve close-before-publication, including native budget cleanup. */
    icount_process_data(cpu);
    completion->closed=true;
    completion->complete(completion->opaque,cpu,run,status);
}
static int run_slice(LqTcgArmRunner *runner,uint64_t limit,
    int (*execute)(CPUState *),LqTcgArmRunResult *output,
    LqTcgArmCompletion complete,void *opaque)''')
    text=replace(text,'    int status = lq_tcg_arm_run_resolved(runner, limit, execute, &result);\n    // Always close, including an execution preflight refusal or native service.\n    icount_process_data(cpu);',
        '''    LqSliceCompletion completion={.complete=complete,.opaque=opaque};
    int status=complete?lq_tcg_arm_run_resolved_complete(runner,limit,execute,slice_complete,&completion,&result):
                        lq_tcg_arm_run_resolved(runner,limit,execute,&result);
    // Entry refusal and the legacy path still close outside BQL, exactly once.
    if(!completion.closed)icount_process_data(cpu);''')
    text+='''
int lq_tcg_arm_run_slice(LqTcgArmRunner *runner,uint64_t limit,
    int (*execute)(CPUState *),LqTcgArmRunResult *output)
{return run_slice(runner,limit,execute,output,NULL,NULL);}
int lq_tcg_arm_run_slice_complete(LqTcgArmRunner *runner,uint64_t limit,
    int (*execute)(CPUState *),LqTcgArmRunResult *output,LqTcgArmCompletion complete,void *opaque)
{if(!complete)return -EINVAL;return run_slice(runner,limit,execute,output,complete,opaque);}
'''
    result['arm_slice.c']=text
    result['arm_slice.h']=replace(result['arm_slice.h'],'#endif',
        '''/* Optional owner completion under BQL, AFTER native counters close.
 * Callback cannot execute/reenter or destroy the CPU. Legacy entry is unchanged. */
int lq_tcg_arm_run_slice_complete(LqTcgArmRunner *,uint64_t,int (*)(CPUState *),
    LqTcgArmRunResult *,LqTcgArmCompletion,void *);
#endif''')
    text=result['arm_instance.c']
    anchor='uint64_t lq_tcg_arm_instance_cycles(const LqTcgArmInstance *instance)'
    text=replace(text,anchor,'''typedef struct LqPublishedCompletion { LqTcgArmInstance *instance; int status; } LqPublishedCompletion;
static void publish_completed_slice(void *opaque,CPUState *cpu,const LqRunResult *run,int status)
{
    LqPublishedCompletion *completion=opaque;
    g_assert(bql_locked() && cpu==completion->instance->cpu && !cpu->icount_budget &&
             !cpu->icount_extra && !cpu->neg.icount_decr.u16.low);
    completion->status=lq_tcg_clock_publish_completed_single(cpu);
    if(!completion->status)qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
}
int lq_tcg_arm_instance_run_published(LqTcgArmInstance *instance,uint64_t limit,
    int (*execute)(CPUState *),LqTcgArmRunResult *out,int *time_status)
{
    if(!instance || instance->phase!=LQ_ARM_INSTANCE_READY)return -EBUSY;
    if(!time_status)return -EINVAL;
    LqPublishedCompletion completion={.instance=instance};
    int status=lq_tcg_arm_run_slice_complete(&instance->runner,limit,execute,out,publish_completed_slice,&completion);
    if(status>=0)*time_status=completion.status;
    return status;
}
'''+anchor)
    result['arm_instance.c']=text
    result['arm_instance.h']=replace(result['arm_instance.h'],'int lq_tcg_arm_instance_reset(LqTcgArmInstance *, LqReset);',
        '''int lq_tcg_arm_instance_run_published(LqTcgArmInstance *,uint64_t,
    int (*)(CPUState *),LqTcgArmRunResult *,int *time_status);
int lq_tcg_arm_instance_reset(LqTcgArmInstance *, LqReset);''')
    text=result['arm_engine.c']
    text=replace(text,'        status=lq_tcg_arm_instance_run(in,c->value,tcg_cpu_exec,&answer);',
        '        int time_status=0;\n        status=lq_tcg_arm_instance_run_published(in,c->value,tcg_cpu_exec,&answer,&time_status);')
    result['arm_engine.c']=replace(text,'.time_status=lq_tcg_arm_instance_native_sync(in)};','.time_status=time_status};')
    return result


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--benchmark',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    bench=json.loads((a.benchmark/'report.json').read_text());base=json.loads((a.benchmark/'native-reference.json').read_text())
    assert bench['passed'] and base['providerSha256']==bench['nativeProviderSha256'];verify(base)
    inputs={str(f.resolve()):sha(f) for f in (a.benchmark/'report.json',a.benchmark/'native-reference.json',Path(__file__))}
    for group in ('inputs','protected','artifacts'):
        for path,digest in bench[group].items():assert sha(path)==digest,path;inputs[path]=digest
    changes=candidate_sources();generated={};artifacts={};commands=[];runs=[];replacements={}
    for name,text in changes.items():
        src=out/name;src.write_bytes(text.encode());generated[str(src)]=sha(src)
        current=ROOT/'engine/cpu/tcg'/name;inputs[str(current)]=sha(current)
    env=dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(k)
    env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    def run(name,cmd,cwd=ROOT,current=None):
        cmd=list(map(str,cmd))
        with (out/(name+'.log')).open('wb') as log:r=subprocess.run(cmd,cwd=cwd,env=current or env,stdout=log,stderr=subprocess.STDOUT,timeout=180)
        log=out/(name+'.log');commands.append(dict(name=name,command=cmd,cwd=str(cwd),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert not r.returncode,(name,log.read_text(errors='replace')[-6000:]);return log.read_bytes()
    for row in base['commands']:
        if '-c' not in row['command']:continue
        old=Path(row['command'][row['command'].index('-c')+1])
        if old.name not in ('arm_engine.c','arm_instance.c','arm_slice.c'):continue
        if not old.is_absolute():old=Path(row['cwd'])/old
        assert old.read_text()==(ROOT/'engine/cpu/tcg'/old.name).read_text()
        dest=out/old.name;scan=list(row['dependencies']);index=next(i for i,v in enumerate(scan) if Path(v).name==old.name);scan[index]=str(dest);scan.insert(1,'-I'+str(out))
        closure=dependencies(run('deps-'+old.stem,scan,row['cwd']),Path(row['cwd']))
        allowed={Path(f).resolve():d for g in ('sourceHashes','externalHashes') for f,d in base[g].items()};allowed.update({Path(f):d for f,d in generated.items()})
        assert all(f in allowed and sha(f)==allowed[f] for f in closure)
        cp=out/(old.stem+'-closure.json');save(cp,{str(f):sha(f) for f in closure});generated[str(cp)]=sha(cp)
        obj=out/(old.stem+'.obj');cmd=list(row['command']);cmd[cmd.index('-c')+1]=str(dest);cmd.insert(1,'-I'+str(out))
        for flag,value in (('-o',obj),('-MF',out/(old.stem+'.d')),('-MQ',obj)):cmd[cmd.index(flag)+1]=str(value)
        run('compile-'+old.stem,cmd,row['cwd']);replacements[row['output']]=str(obj);artifacts[str(obj)]=sha(obj)
    assert len(replacements)==3
    link=list(base['linkCommand']);index=next(i for i,v in enumerate(link) if v.startswith('@'));objects=shlex.split(Path(link[index][1:]).read_text())
    assert all(objects.count(f)==1 for f in replacements)
    rsp=out/'objects.rsp';rsp.write_bytes(('\n'.join(shlex.quote(replacements.get(v,v)) for v in objects)+'\n').encode());generated[str(rsp)]=sha(rsp)
    dll=out/'completion-provider.dll';link[index]='@'+str(rsp);link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
    run('link',link,base['commands'][0]['cwd']);artifacts[str(dll)]=sha(dll)
    template=next(c['command'] for c in bench['commands'] if c['name']=='pair-0-msvc')
    for pair in range(14):
        for variant in (('baseline','completion') if pair%2==0 else ('completion','baseline')):
            cmd=list(template);cmd[1]=str(dll if variant=='completion' else base['provider']);text=run(str(pair)+'-'+variant,cmd).decode(errors='replace')
            row=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('checkedIrqBench=')))
            assert row['passed'] and row['interrupts']==10000 and row['affinityRestored'] and not row['profileEnabled']
            runs.append(dict(pair=pair,variant=variant,**row));save(out/'runs.json',runs)
    verify(base)
    for group in (inputs,generated,artifacts):
        for f,digest in group.items():assert sha(f)==digest,f
    medians={str(block):{v:statistics.median(r['achievedFactor'] for r in runs if r['pair']//7==block and r['variant']==v)
        for v in ('baseline','completion')} for block in (0,1)}
    save(out/'report.json',dict(passed=True,inputs=inputs,generated=generated,artifacts=artifacts,commands=commands,runs=runs,medians=medians,
        nativeUnitsRebuilt=3,nativeUnitsReused=913,privateHeadersChanged=2,publicAbiChanged=False,grantsChanged=False,
        productionChanged=False,fullNativeRebuild=False,fullCorpusPassed=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,medians=medians,output=str(out))))


if __name__=='__main__':main()
