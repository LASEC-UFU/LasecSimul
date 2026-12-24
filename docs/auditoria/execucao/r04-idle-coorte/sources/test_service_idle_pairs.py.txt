"""Compare planned/unplanned two-core idle using frozen, already compiled clients.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,subprocess
from pathlib import Path
from test_service_api import ROOT,save,sha,vc_environment

def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--reference',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    reference=a.reference.resolve();report=json.loads(reference.read_text());assert report['passed'] and report['planned']
    epoch=reference.parent/'epoch.json';assert sha(epoch)==report['epochSha256'];state=json.loads(epoch.read_text())
    inputs={**state['inputs'],**state['external'],**report['executables'],str(reference):sha(reference),str(epoch):sha(epoch),str(Path(__file__).resolve()):sha(__file__)}
    for build in report['buildState'].values():inputs.update(build['objects'])
    def verify():
        for f,h in inputs.items():assert sha(f)==h,f
    verify();save(out/'inputs.json',inputs);runs=[];pairs=[];traces={}
    for compiler in ['gcc','msvc']:
        env=vc_environment() if compiler=='msvc' else dict(os.environ)
        env['PATH']='C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        env['LASECSIMUL_LQEMU_CLOCK']='rational';env.pop('LASECSIMUL_TEST_PLANNED_IDLE',None)
        env['LASECSIMUL_LQEMU_IDLE_HORIZON']='1';env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']='0'
        for chip in ['integer','fractional']:
            for factor in ['1','1.5','2','2.5','3','0']:
                for mode in ['systick','peer-systick','external','peer-external','cancel','timer-cancel']:
                    seed=next(r for r in report['runs'] if r['label']=='idle-'+compiler+'-'+chip+'-0-'+mode)
                    cmd=list(seed['command']);cmd[-2]=factor;pair=[]
                    for planned in [False,True]:
                        current=dict(env)
                        if planned:current['LASECSIMUL_TEST_PLANNED_IDLE']='1'
                        label=compiler+'-'+chip+'-'+factor+'-'+mode+('-planned' if planned else '-baseline')
                        with (out/(label+'.log')).open('wb') as log:
                            result=subprocess.run(cmd,env=current,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,timeout=90)
                        text=(out/(label+'.log')).read_text(encoding='utf-8',errors='replace')
                        row=dict(label=label,command=cmd,planned=planned,returncode=result.returncode,logSha256=sha(out/(label+'.log')))
                        runs.append(row);save(out/'runs.json',runs)
                        assert result.returncode==0 and 'SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1' in text,label
                        assert 'quarantined' not in text and 'shutdown failed' not in text
                        assert ('PLANNED_IDLE enabled=1 queries=6' if planned else 'PLANNED_IDLE enabled=0 queries=0 sleepingSamples=0') in text,label
                        trace=text.split('trace=')[-1].strip();assert trace and 'trace=' in text
                        key=(chip,mode)
                        if key in traces:assert trace==traces[key],label
                        else:traces[key]=trace
                        pair.append(trace)
                    assert pair[0]==pair[1]
                    pairs.append(dict(compiler=compiler,chip=chip,factor=factor,mode=mode,trace=pair[0],equal=True))
                    save(out/'pairs.json',pairs)
    verify();save(out/'report.json',dict(passed=True,inputs=inputs,runs=runs,pairs=pairs,
        reusedExecutables=True,compiled=False,logicalSessions=6*len(runs),
        scope='Two-core native idle planned/unplanned, exact traces, 16/12 MHz, both compilers and factors; not mixed circuit, hardware, throughput or long soak'))
    print(json.dumps(dict(passed=True,pairs=len(pairs),runs=len(runs),sessions=6*len(runs),output=str(out))))

if __name__=='__main__':main()
