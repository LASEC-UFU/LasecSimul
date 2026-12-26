# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare default-off admission cost using an existing IRQ100k benchmark."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from test_context_retirement import verify
from test_service_api import ROOT,sha,save
from compare_irq_mmio_trace import parse_trace,compare,fixture_oracle,controls


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','reference','benchmark','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--current-core',type=Path,help='Verified current production Core graph with separate uninstrumented/trace clients')
    p.add_argument('--reference-core',type=Path,help='Frozen historical Core clients for a Core comparison; keeps all historical artifacts strict')
    a=p.parse_args();native=json.loads(a.native.read_text());base=json.loads(a.reference.read_text());bench=json.loads(a.benchmark.read_text())
    assert base['passed'] and native['passed'] and bench['passed'];verify(base);verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);dll=Path(native['provider'])
    inputs={str(file.resolve()):sha(file) for file in (a.native,a.reference,a.benchmark,Path(__file__))}
    for name in ('test_service_api.py','test_context_retirement.py','compare_irq_mmio_trace.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    protected={};commands=[];artifacts={};measurements=[]
    env=dict(os.environ);env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    def run(name,command,cwd=ROOT,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        for value in command:
            path=Path(value)
            if path.is_file():
                digest=sha(path);key=str(path.resolve())
                assert key not in protected or protected[key]==digest,path
                protected[key]=digest
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=300)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);raw=log.read_bytes();assert r.returncode==expected,(name,raw[-2000:]);return raw
    template=next(row['command'] for row in bench['commands'] if row['name']=='0-exclusive-reference')
    traced=next(row['command'][0] for row in bench['commands'] if row['name']=='reference-exclusive-trace')
    broken=next(row['command'][3] for row in bench['commands'] if row['name']=='reference-exclusive-negative')
    for value in (*template[2:4],broken):assert sha(value)==bench['protected'][value],value
    if a.current_core:
        current=json.loads(a.current_core.read_text(encoding='utf-8'));assert current['passed'] and current['currentCoreObjectGraph']
        inputs[str(a.current_core.resolve())]=sha(a.current_core)
        for group in ('inputs','protected','artifacts'):
            for file,digest in current[group].items():assert sha(file)==digest,file;protected[file]=digest
        template=list(template);template[0]=current['binaries']['benchmark'];traced=current['binaries']['traced']
    clients={'reference':template[0],'candidate':template[0]};traces={'reference':traced,'candidate':traced};historical_differences={}
    if a.reference_core:
        assert a.current_core
        previous=json.loads(a.reference_core.read_text(encoding='utf-8'))
        assert previous['passed'] and previous['currentCoreObjectGraph']
        inputs[str(a.reference_core.resolve())]=sha(a.reference_core)
        for group in ('inputs','protected','artifacts'):
            for file,digest in previous[group].items():
                path=Path(file);actual=sha(path)
                if actual!=digest and group!='artifacts' and path.is_relative_to(ROOT) and path.suffix in ('.c','.h','.cpp','.hpp','.txt','.cmake','.py','.inc'):
                    historical_differences[file]=dict(recordedSha256=digest,currentSha256=actual)
                else:assert actual==digest,file;protected[file]=digest
        clients['reference']=previous['binaries']['benchmark'];traces['reference']=previous['binaries']['traced']
    providers={'reference':Path(base['provider']),'candidate':dll};states=[];streams=[]
    for variant,provider in providers.items():
        for backend in ('exclusive','service'):
            state=out/(variant+'-'+backend+'-state.json')
            raw=run('trace-'+variant+'-'+backend,[traces[variant],provider,*template[2:10],backend,state])
            stream=parse_trace(raw.decode());fixture_oracle(stream);streams.append(stream);states.append(json.loads(state.read_text()));artifacts[str(state)]=sha(state)
            bad=[clients[variant],provider,*template[2:10],backend];bad[3]=broken
            assert b'before==warmup/(1000000000/hz)-1' in run('negative-'+variant+'-'+backend,bad,expected=1)
    for stream in streams:compare(streams[0],stream)
    assert all(state==states[0] for state in states);trace_controls=controls(streams[0])
    for pair in range(14):
        for backend in (('exclusive','service') if pair%2==0 else ('service','exclusive')):
            for variant in (('reference','candidate') if pair%2==0 else ('candidate','reference')):
                raw=run(f'perf-{pair}-{backend}-{variant}',[clients[variant],providers[variant],*template[2:10],backend])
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
        nativeReport=str(a.native.resolve()),nativeReportSha256=sha(a.native),mmioEqual=True,ramEqual=True,traceControls=trace_controls,
        admissionEnabled=False,grantsChanged=False,currentCoreObjectGraph=bool(a.current_core),compilerJobs=0,
        comparisonAxis='core' if a.reference_core else 'provider',historicalCoreSourceDifferences=historical_differences,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=stats)))


if __name__=='__main__':main()
