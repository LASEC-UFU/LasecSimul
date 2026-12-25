# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure a private prepared-account guard without changing ARM grants."""
import argparse
import copy
import json
import os
from pathlib import Path
import shlex
import shutil
import statistics
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT,sha,save
from compare_irq_mmio_trace import parse_trace,compare,fixture_oracle,controls

OLD="    icount_update(cpu);"
NEW="""    /* Budget exhaustion can already have flushed the native counters. Keep
     * the full update for pending instructions, sleep/stop transitions or peers.
     * The matching process_data still closes and publishes the transaction. */
    if ((uint64_t)cpu->icount_budget !=
            cpu->neg.icount_decr.u16.low + (uint64_t)cpu->icount_extra ||
        cpu->halted || cpu->stop || cpu->stopped || first_cpu != cpu || CPU_NEXT(cpu)) {
        icount_update(cpu);
    }"""


def candidate(raw):
    text=raw.decode('utf-8').replace('\r\n','\n');assert text.count(OLD)==1
    return text.replace(OLD,NEW).encode()


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','benchmark','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();base=json.loads(a.native.read_text());bench=json.loads(a.benchmark.read_text())
    assert base['passed'] and bench['passed'];verify(base)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.benchmark,Path(__file__))}
    for name in ('test_service_api.py','test_context_retirement.py','prepare_provider_resources.py','compare_irq_mmio_trace.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    protected={}
    for group in ('inputs','protected','artifacts'):
        for file,digest in bench.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    row=next(row for row in base['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c')+1]).name=='prepared_run.c')
    original=Path(row['command'][row['command'].index('-c')+1]);own=ROOT/'engine/cpu/tcg/prepared_run.c'
    assert own.read_bytes().replace(b'\r\n',b'\n')==original.read_bytes().replace(b'\r\n',b'\n')
    inputs[str(own)]=sha(own);inputs[str(original)]=sha(original)
    source=out/'source';source.mkdir();shutil.copy2(own,source/'before-prepared_run.c');shutil.copy2(__file__,source/Path(__file__).name)
    target=source/'prepared_run.c';target.write_bytes(candidate(original.read_bytes()))
    env=dict(os.environ);env['PATH']=str(Path(row['command'][0]).parent)+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    commands=[];artifacts={};measurements=[]
    def run(name,command,cwd=ROOT,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);raw=log.read_bytes();assert r.returncode==expected,(name,raw[-2000:]);return raw
    obj=out/'prepared_run.obj';command=list(row['command']);command[command.index('-c')+1]=str(target);command.insert(1,'-I'+str(original.parent))
    for flag,value in (('-o',obj),('-MF',out/'prepared_run.d'),('-MQ',obj)):command[command.index(flag)+1]=str(value)
    scan=[];skip=False
    for value in command:
        if skip:skip=False;continue
        if value in ('-o','-MF','-MQ','-MT'):skip=True;continue
        if value in ('-MD','-MMD'):continue
        if value=='-c':scan.extend(('-M','-MT','account-guard-deps'));continue
        scan.append(value)
    closure=dependencies(run('dependencies',scan,row['cwd']),Path(row['cwd']))
    allowed={Path(file).resolve():digest for group in ('sourceHashes','dependencyHashes','externalHashes') for file,digest in base[group].items()};allowed[target]=sha(target)
    assert all(file in allowed and sha(file)==allowed[file] for file in closure)
    save(out/'closure.json',{str(file):sha(file) for file in closure});run('compile',command,row['cwd'])
    link=list(base['linkCommand']);i=next(i for i,value in enumerate(link) if value.startswith('@'));old_rsp=Path(link[i][1:]);objects=shlex.split(old_rsp.read_text());assert objects.count(row['output'])==1
    rsp=out/'objects.rsp';rsp.write_text('\n'.join(shlex.quote(str(obj) if value==row['output'] else value) for value in objects)+'\n',encoding='utf-8',newline='\n')
    link[i]='@'+str(rsp);dll=out/'provider.dll';link[link.index('-o')+1]=str(dll)
    link=[('-Wl,-Map,'+str(out/'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link];run('link',link,row['cwd'])
    native=copy.deepcopy(base);native['sourceHashes'].pop(str(original));native['sourceHashes'][str(target)]=sha(target)
    native['dependencyHashes'].pop(str(original),None);native['dependencyHashes'].update({str(file):sha(file) for file in closure})
    native['objectHashes'].pop(row['output']);native['objectHashes'][str(obj)]=sha(obj)
    native['linkInputHashes'].pop(row['output'],None);native['linkInputHashes'][str(obj)]=sha(obj)
    native['linkInputHashes'].pop(str(old_rsp),None);native['linkInputHashes'][str(rsp)]=sha(rsp)
    save(out/'build-recipe.json',dict(kind='prepared-account-guard-v1',parentNativeReportSha256=sha(a.native),sourceSha256=sha(target)))
    native.update(provider=str(dll),providerSha256=sha(dll),nativeObjectReuse=True,reusedObjects=721,recompiledUnits=1,fullNativeRebuild=False,
        parentNativeReportSha256=sha(a.native),recipeSha256=sha(out/'build-recipe.json'),executions=list(commands),
        commands=[dict(row,command=command,dependencies=scan,output=str(obj))],linkCommand=link,diagnosticHooks=False)
    verify(native);save(out/'native-report.json',native)
    for file in (target,obj,dll,rsp,out/'native-report.json',out/'closure.json',out/'build-recipe.json'):artifacts[str(file)]=sha(file)
    template=next(row['command'] for row in bench['commands'] if row['name']=='0-exclusive-reference')
    traced=next(row['command'][0] for row in bench['commands'] if row['name']=='reference-exclusive-trace')
    broken=next(row['command'][3] for row in bench['commands'] if row['name']=='reference-exclusive-negative')
    providers={'reference':Path(base['provider']),'candidate':dll};states=[];streams=[]
    for variant,provider in providers.items():
        for backend in ('exclusive','service'):
            state=out/(variant+'-'+backend+'-state.json')
            raw=run('trace-'+variant+'-'+backend,[traced,provider,*template[2:10],backend,state])
            stream=parse_trace(raw.decode());fixture_oracle(stream);streams.append(stream);states.append(json.loads(state.read_text()));artifacts[str(state)]=sha(state)
            bad=[template[0],provider,*template[2:10],backend];bad[3]=broken
            assert b'before==warmup/(1000000000/hz)-1' in run('negative-'+variant+'-'+backend,bad,expected=1)
    for stream in streams:compare(streams[0],stream)
    assert all(state==states[0] for state in states);trace_controls=controls(streams[0])
    for pair in range(14):
        for backend in (('exclusive','service') if pair%2==0 else ('service','exclusive')):
            for variant in (('reference','candidate') if pair%2==0 else ('candidate','reference')):
                raw=run(f'perf-{pair}-{backend}-{variant}',[template[0],providers[variant],*template[2:10],backend])
                result=json.loads(next(line.split(b'=',1)[1] for line in raw.splitlines() if line.startswith(b'checkedIrqBench=')))
                assert result['passed'] and result['interrupts']==10000 and result['affinityRestored'] and result['shutdownCompleted'] and not result['profileEnabled'] and not result['stateSnapshot']
                measurements.append(dict(pair=pair,backendName=backend,variant=variant,**result));save(out/'performance.json',measurements)
    stats={}
    for backend in ('exclusive','service'):
        ratios=[next(row['achievedFactor'] for row in measurements if row['pair']==pair and row['backendName']==backend and row['variant']=='candidate')/next(row['achievedFactor'] for row in measurements if row['pair']==pair and row['backendName']==backend and row['variant']=='reference') for pair in range(14)]
        stats[backend]=dict(medianPairedRatio=statistics.median(ratios),fasterPairs=sum(x>1 for x in ratios),pairedRatios=ratios,
            blocks={str(block):{variant:statistics.median(row['achievedFactor'] for row in measurements if row['backendName']==backend and row['variant']==variant and row['pair']//7==block) for variant in providers} for block in (0,1)})
    verify(base);verify(native)
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,performance=measurements,statistics=stats,
        nativeReport=str(out/'native-report.json'),nativeReportSha256=sha(out/'native-report.json'),mmioEqual=True,ramEqual=True,traceControls=trace_controls,
        queueAdmissionAndRaceTested=False,promoted=False,grantsChanged=False,compilerJobs=1,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=stats)))


if __name__=='__main__':main()
