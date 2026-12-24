"""Same-binary on/off pairs for the guarded empty-pump experiment.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,json,os,statistics,subprocess
from pathlib import Path
from test_service_api import ROOT,sha,save
def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--built',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--regression',type=Path,action='append',required=True)
    p.add_argument('--rounds',type=int,choices=range(7,29),default=7)
    a=p.parse_args();out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    built=json.loads((a.built/'report.json').read_text());assert built['passed']
    inputs=json.loads((a.built/'inputs.json').read_text());inputs[str(a.built/'benchmark.exe')]=built['binarySha256'];inputs[str(Path(__file__).resolve())]=sha(__file__)
    inputs[str((a.built/'report.json').resolve())]=sha(a.built/'report.json')
    for name,h in built['firmwareSha256'].items():inputs[str(a.built/name)]=h
    for path in a.regression:
        r=json.loads(path.read_text());assert r['passed'];inputs[str(path.resolve())]=sha(path)
    def verify():
        for f,h in inputs.items():assert sha(f)==h,f
    verify();save(out/'inputs.json',inputs)
    templates={int(c['name'].split('-')[-1]):c['command'] for c in json.loads((a.built/'commands.json').read_text()) if c['name'].startswith('measured-0-')};assert len(templates)==3
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_TEST_','LASECSIMUL_TEST_','LASECSIMUL_LQEMU_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1');commands=[];rows=[]
    before=subprocess.check_output(['powercfg','/getactivescheme']).decode(errors='replace');save(out/'host.json',dict(powerScheme=before,ownerCpu=4,logicalCpus=os.cpu_count()))
    def case(hz,mode,name,profile=False):
        cmd=templates[hz][:];cmd[4]=str({1000:1000,10000:500,100000:100}[hz]);cmd[-2]='1' if profile else '0';env['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP']=mode
        with (out/(name+'.log')).open('wb') as f:r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT,timeout=120)
        commands.append(dict(name=name,command=cmd,skipEmptyPump=mode,returncode=r.returncode,log=name+'.log',logSha256=sha(out/(name+'.log'))));save(out/'commands.json',commands);assert not r.returncode,name
        text=(out/(name+'.log')).read_text();v=json.loads(next(s.split('=',1)[1] for s in text.splitlines() if s.startswith('checkedIrqBench=')))
        assert v['passed'] and v['affinityRestored'] and v['profileEnabled']==profile and v['interrupts']*1000000000==hz*v['measuredVirtualNs']
        return dict(name=name,mode=mode,**v)
    for n in range(a.rounds):
        for hz in ([100000,10000,1000] if n%2==0 else [1000,10000,100000]):
            for mode in (['0','1'] if n%2==0 else ['1','0']):rows.append(case(hz,mode,str(n)+'-'+str(hz)+'-'+mode));save(out/'runs.json',rows)
    diagnostics=[case(100000,m,'profile-'+m,True) for m in ['0','1']];assert diagnostics[1]['events']<diagnostics[0]['events'],'optimization was not exercised'
    stats={str(hz):{m:statistics.median(r['achievedFactor'] for r in rows if r['irqHz']==hz and r['mode']==m) for m in ['0','1']} for hz in [1000,10000,100000]}
    assert subprocess.check_output(['powercfg','/getactivescheme']).decode(errors='replace')==before;verify()
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,rows=rows,diagnostics=diagnostics,medians=stats,sameBinary=True,selectionExplicit=True,rounds=a.rounds,historicalRegressionResolved=False,globalSpeedAcceptance=False))
    print(json.dumps(dict(output=str(out),medians=stats)))
if __name__=='__main__':main()
