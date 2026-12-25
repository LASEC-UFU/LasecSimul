# SPDX-License-Identifier: GPL-3.0-or-later
"""Measure the changed Scheduler's default path using otherwise identical Core graphs."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
from test_context_retirement import verify
from test_service_api import ROOT,sha,save,vc_environment


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','candidate','native','benchmark','before','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();reference=json.loads(a.reference.read_text());candidate=json.loads(a.candidate.read_text());native=json.loads(a.native.read_text());bench=json.loads(a.benchmark.read_text())
    assert reference['passed'] and candidate['passed'] and bench['passed'];verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);inputs={str(file.resolve()):sha(file) for file in (a.reference,a.candidate,a.native,a.benchmark,Path(__file__))};protected={};bindings=[];commands=[]
    historical={ROOT/'core/src/mcu/lqemu'/name:a.before/('before-'+name) for name in ('CheckedCpuScheduler.cpp','CheckedCpuScheduler.hpp')}
    for path,report in ((a.reference,reference),(a.candidate,candidate)):
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():
                current=Path(file).resolve()
                if sha(current)!=digest:
                    snapshot=historical.get(current,path.parent/current.name)
                    assert current in {*historical,ROOT/'engine/tests/core_io_admission.cpp',ROOT/'engine/tests/core_scheduler_io_admission.cpp'} and sha(snapshot)==digest,file
                    protected[str(snapshot.resolve())]=digest;bindings.append(dict(recordedPath=file,snapshot=str(snapshot.resolve()),sha256=digest))
                else:protected[str(current)]=digest
    env=vc_environment()
    def run(name,command,cwd=out,expected=0):
        command=list(map(str,command));log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=command,cwd=str(cwd),returncode=r.returncode,expected=expected,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(errors='replace');assert r.returncode==expected,(name,body[-3000:]);return body
    original=ROOT/'engine/tests/core_checked_irq_bench.cpp';source=out/original.name;shutil.copy2(original,source);inputs[str(original)]=sha(original)
    compile=list(next(row['command'] for row in candidate['commands'] if row['name']=='compile-core_scheduler_io_admission.cpp'))
    obj=out/'benchmark.obj';compile[-1]=str(source);compile=['/Fo'+str(obj) if v.startswith('/Fo') else '/Fd'+str(out/'benchmark.pdb') if v.startswith('/Fd') else v for v in compile]
    body=run('compile-benchmark',compile)
    for line in body.splitlines():
        match=re.match(r'Note: including file:\s+(.*)',line)
        if match:inputs[str(Path(match[1].strip()).resolve())]=sha(match[1].strip())
    executables={}
    for variant,report in (('reference',reference),('candidate',candidate)):
        row=next(row for row in report['commands'] if row['name'] in ('link-lasecsimul-core',))
        command=list(row['command']);entry=next(v for v in command if v.endswith('.obj') and Path(v).name=='main.obj');command.remove(entry);command.append(str(obj))
        exe=out/(variant+'.exe');executables[variant]=exe
        command=['/OUT:'+str(exe) if v.startswith('/OUT:') else '/PDB:'+str(out/(variant+'.pdb')) if v.startswith('/PDB:') else '/IMPLIB:'+str(out/(variant+'.lib')) if v.startswith('/IMPLIB:') else '/MAP:'+str(out/(variant+'.map')) if v.startswith('/MAP:') else v for v in command]
        run('link-'+variant,command)
    env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_DISCRETE_ADMISSION='0',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    template=next(row['command'] for row in bench['commands'] if row['name']=='0-exclusive-reference')
    broken=next(row['command'][3] for row in bench['commands'] if row['name']=='reference-exclusive-negative')
    for file in (*template[2:4],broken):protected[str(Path(file).resolve())]=sha(file)
    states=[]
    for variant,exe in executables.items():
      for backend in ('exclusive','service'):
        command=[exe,native['provider'],*template[2:10],backend];negative=list(command);negative[3]=broken
        body=run('negative-'+variant+'-'+backend,negative,cwd=ROOT,expected=1);assert 'before==warmup/(1000000000/hz)-1' in body
        state=out/(variant+'-'+backend+'-state.json');run('state-'+variant+'-'+backend,[*command,state],cwd=ROOT);states.append(json.loads(state.read_text()))
    assert all(state==states[0] for state in states)
    measurements=[]
    for pair in range(14):
      for backend in (('exclusive','service') if pair%2==0 else ('service','exclusive')):
       for variant in (('reference','candidate') if pair%2==0 else ('candidate','reference')):
        body=run(f'perf-{pair}-{backend}-{variant}',[executables[variant],native['provider'],*template[2:10],backend],cwd=ROOT)
        result=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
        assert result['passed'] and result['interrupts']==10000 and result['affinityRestored'] and result['shutdownCompleted'] and not result['profileEnabled'] and not result['stateSnapshot']
        measurements.append(dict(pair=pair,backendName=backend,variant=variant,**result));save(out/'performance.json',measurements)
    stats={}
    for backend in ('exclusive','service'):
        ratios=[next(row['achievedFactor'] for row in measurements if row['pair']==pair and row['backendName']==backend and row['variant']=='candidate')/next(row['achievedFactor'] for row in measurements if row['pair']==pair and row['backendName']==backend and row['variant']=='reference') for pair in range(14)]
        stats[backend]=dict(medianPairedRatio=statistics.median(ratios),fasterPairs=sum(x>1 for x in ratios),pairedRatios=ratios,
            blocks={str(block):{variant:statistics.median(row['achievedFactor'] for row in measurements if row['backendName']==backend and row['variant']==variant and row['pair']//7==block) for variant in executables} for block in (0,1)})
    verify(native)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    artifacts={str(file):sha(file) for file in (source,obj,*executables.values(),*out.glob('*-state.json'))}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,artifacts=artifacts,commands=commands,historicalSourceBindings=bindings,
        performance=measurements,statistics=stats,ramEqual=True,negativeControls=4,measuredWindows=56,admissionEnabled=False,compilerJobs=1,compilationDuringMeasurement=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=stats)))


if __name__=='__main__':main()
