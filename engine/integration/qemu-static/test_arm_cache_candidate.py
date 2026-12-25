# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate cache-budget memory, frozen ARM corpus, MMIO/RAM and IRQ throughput."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import time
from test_service_api import ROOT,sha,save
from test_context_retirement import verify
from test_native_sdk_equivalence import idle_trace
from compare_irq_mmio_trace import parse_trace,compare,fixture_oracle,controls


def normalized(raw,cache_bytes,idle=False):
    matches=list(re.finditer(rb'TCG executable cache released bytes=([0-9]+); JIT unregistered',raw))
    assert matches and all(int(match[1])==cache_bytes for match in matches)
    result=re.sub(rb'(TCG executable cache released bytes=)[0-9]+(; JIT unregistered)',rb'\1<cache-bytes>\2',raw)
    return idle_trace(result)[0] if idle else result


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('candidate','native','service','corpus','benchmark','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--historical-driver',type=Path,help='Exact preserved SDK driver referenced by the frozen corpus')
    args=p.parse_args();out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
    loaded={name:json.loads(getattr(args,name).read_text()) for name in ('candidate','native','service','corpus','benchmark')}
    candidate,native,service,corpus,bench=[loaded[name] for name in ('candidate','native','service','corpus','benchmark')]
    assert all(report['passed'] for report in loaded.values());verify(native)
    candidate_native=json.loads(Path(candidate['nativeReport']).read_text());verify(candidate_native)
    assert candidate['tcgCacheMiB']==64
    inputs={str(getattr(args,name).resolve()):sha(getattr(args,name)) for name in loaded}
    for name in ('test_arm_cache_candidate.py','test_native_sdk_equivalence.py','compare_irq_mmio_trace.py','test_service_api.py','test_context_retirement.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    protected={};artifacts={};commands=[];memory=[];replays=[];measured=[];historical_bindings=[]
    for report in (candidate,service,corpus,bench):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():
                if sha(file)!=digest:
                    assert report is corpus and group=='inputs' and args.historical_driver is not None,file
                    assert Path(file).resolve()==Path(__file__).with_name('native_packet_sdk.py').resolve(),file
                    snapshot=args.historical_driver.resolve();assert snapshot!=Path(file).resolve() and sha(snapshot)==digest
                    protected[str(snapshot)]=digest
                    historical_bindings.append(dict(recordedPath=file,snapshot=str(snapshot),sha256=digest,executed=False))
                else:protected[file]=digest
    env=dict(os.environ);env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    base_dll=Path(native['provider']);new_dll=Path(candidate['provider']);providers={'default':base_dll,'cache64':new_dll}
    def run(name,command,current=None,expected=0):
        command=list(map(str,command));log=out/(name+'.log');started=time.perf_counter()
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=current or env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log),wallSeconds=time.perf_counter()-started))
        save(out/'commands.json',commands);raw=log.read_bytes();assert r.returncode==expected,(name,raw[-2000:]);return raw
    descriptor=next(row['command'][2] for row in service['commands'] if row['name']=='gcc-normal-1000')
    for compiler in ('gcc','msvc'):
        exe=next(Path(file) for file in service['artifacts'] if Path(file).name=='service.exe' and Path(file).parent.name==compiler)
        for mode in ('normal','frontier','throw'):
            observed=[]
            for variant,dll in providers.items():
                raw=run('memory-'+compiler+'-'+mode+'-'+variant,[exe,dll,descriptor,mode,'64'],dict(env,LASECSIMUL_LQEMU_CLOCK='rational'))
                samples=[json.loads(line.split(b'=',1)[1]) for line in raw.splitlines() if line.startswith(b'SERVICE_RESOURCE_SAMPLE=')]
                assert len(samples)==1 and samples[0]['round']==64
                text=raw.decode();assert 'sessions=65 ' in text and 'terminalClosed=1' in text and 'cleanup quarantined' not in text
                functional=b'\n'.join(line for line in raw.splitlines() if not line.startswith(b'SERVICE_RESOURCE_SAMPLE='))
                observed.append(normalized(functional,2**30 if variant=='default' else 64*2**20))
                memory.append(dict(compiler=compiler,mode=mode,variant=variant,**samples[0]));save(out/'memory.json',memory)
            assert observed[0]==observed[1]
    corpus_commands={row['name']:row for row in corpus['commands']};index={Path(file).resolve():digest for group in ('inputs','protected','artifacts') for file,digest in corpus.get(group,{}).items()}
    for row in corpus['runs']:
        old=corpus_commands[row['name']];log=args.corpus.parent/old['log'];assert sha(log)==old['logSha256'];expected=log.read_bytes();command=list(old['command'])
        assert sum(value==corpus['provider'] for value in command)==1
        for i,value in enumerate(command):
            if value==corpus['provider']:command[i]=str(new_dll)
            elif Path(value).is_file():
                file=Path(value).resolve();assert file in index and sha(file)==index[file];protected[str(file)]=index[file]
        current=dict(env);current.update(row['environment']);actual=run('corpus-'+row['name'],command,current)
        idle=Path(command[0]).name=='idle-client.exe'
        assert normalized(actual,64*2**20,idle)==normalized(expected,2**30,idle),row['name']
        replays.append(dict(name=row['name'],kind=row['kind'],passed=True,cacheBytesChecked=64*2**20,idleRetryCounterNormalized=idle,allOtherBytesEqual=True));save(out/'corpus.json',replays)
        if len(replays)%25==0:print(json.dumps(dict(corpusCompleted=len(replays))),flush=True)
    assert Counter(row['kind'] for row in replays)==dict(client=20,scheduler=12,arduino=48,hal=67)
    sample_log=args.corpus.parent/corpus_commands[corpus['runs'][0]['name']]['log'];sample=sample_log.read_bytes()
    defects={b'JIT unregistered':b'JIT leaked',b'guest=39':b'guest=38'};normalizer_controls=[]
    for old,new in defects.items():
        if old not in sample:continue
        mutant=sample.replace(old,new)
        try:accepted=normalized(mutant,2**30)==normalized(sample,2**30)
        except AssertionError:accepted=False
        assert not accepted;normalizer_controls.append(old.decode())
    try:normalized(sample,64*2**20);raise RuntimeError('Wrong cache size accepted')
    except AssertionError:normalizer_controls.append('wrong-cache-bytes')
    template=next(row['command'] for row in bench['commands'] if row['name']=='0-exclusive-reference')
    traced=next(row['command'][0] for row in bench['commands'] if row['name']=='reference-exclusive-trace')
    broken=next(row['command'][3] for row in bench['commands'] if row['name']=='reference-exclusive-negative')
    states=[];streams=[]
    for variant,dll in providers.items():
        for backend in ('exclusive','service'):
            state=out/(variant+'-'+backend+'-state.json')
            raw=run('trace-'+variant+'-'+backend,[traced,dll,*template[2:10],backend,state],dict(env,LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1'))
            stream=parse_trace(raw.decode());fixture_oracle(stream);streams.append(stream);states.append(json.loads(state.read_text()));artifacts[str(state)]=sha(state)
            command=[template[0],dll,*template[2:10],backend];command[3]=broken
            assert b'before==warmup/(1000000000/hz)-1' in run('negative-'+variant+'-'+backend,command,dict(env,LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1'),1)
    for stream in streams:compare(streams[0],stream)
    assert all(state==states[0] for state in states);trace_controls=controls(streams[0])
    for pair in range(14):
        for backend in (('exclusive','service') if pair%2==0 else ('service','exclusive')):
            for variant in (('default','cache64') if pair%2==0 else ('cache64','default')):
                raw=run(f'perf-{pair}-{backend}-{variant}',[template[0],providers[variant],*template[2:10],backend],dict(env,LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1'))
                record=json.loads(next(line.split(b'=',1)[1] for line in raw.splitlines() if line.startswith(b'checkedIrqBench=')))
                assert record['passed'] and record['interrupts']==10000 and record['affinityRestored'] and record['shutdownCompleted'] and not record['profileEnabled'] and not record['stateSnapshot']
                measured.append(dict(pair=pair,backendName=backend,variant=variant,**record));save(out/'performance.json',measured)
    stats={}
    for backend in ('exclusive','service'):
        ratios=[next(row['achievedFactor'] for row in measured if row['pair']==pair and row['backendName']==backend and row['variant']=='cache64')/next(row['achievedFactor'] for row in measured if row['pair']==pair and row['backendName']==backend and row['variant']=='default') for pair in range(14)]
        stats[backend]=dict(medianPairedRatio=statistics.median(ratios),fasterPairs=sum(value>1 for value in ratios),pairedRatios=ratios,
            blocks={str(block):{variant:statistics.median(row['achievedFactor'] for row in measured if row['backendName']==backend and row['variant']==variant and row['pair']//7==block) for variant in providers} for block in (0,1)})
    verify(native);verify(candidate_native)
    for file,digest in {**inputs,**protected,**artifacts}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,memory=memory,corpus=replays,performance=measured,statistics=stats,
        historicalSourceBindings=historical_bindings,normalizerControls=normalizer_controls,traceControls=trace_controls,mmioEqual=True,ramEqual=True,cacheMiB=64,promoted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,corpus=len(replays),statistics=stats)))


if __name__=='__main__':main()
