"""Repeat resident-owner Stop/Start without changing the accepted source epoch.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse,concurrent.futures,json,os,re,subprocess,time
from pathlib import Path
from test_service_api import ROOT,sha,save

def main():
    if not __debug__:raise SystemExit('Lifecycle verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--accepted',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--jobs',type=int,default=6)
    a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False)
    report=json.loads((a.accepted/'report.json').read_text(encoding='utf-8'));assert report['passed']
    epoch=json.loads((a.accepted/'epoch.json').read_text(encoding='utf-8'))
    def verify():
        for name,digest in epoch['sources'].items():assert sha(ROOT/name)==digest,name
        for group in ('external','protected'):
            for name,digest in epoch[group].items():assert sha(name)==digest,name
    verify()
    exe=a.accepted/'build/checked_mcu_group_test.exe';binary=sha(exe)
    env=dict(os.environ);env['LASECSIMUL_LQEMU_CLOCK']='rational';cases=[]
    # Diagnostic gate fixed before execution: catch repeated retained image /
    # binding growth. A bounded result is not an allocator/leak proof or an
    # active-firmware hours-long soak.
    growth_limit=8*1024*1024
    save(a.output/'inputs.json',dict(epochSha256=sha(a.accepted/'epoch.json'),binarySha256=binary,
         cycles=1000,warmup=100,privateGrowthLimitBytes=growth_limit,runnerSha256=sha(__file__)))
    def run(entry):
        cmd=entry['command'][:];assert cmd[-2]=='--cycles';cmd[-1]='1000'
        name=entry['name'];start=time.monotonic()
        with (a.output/(name+'.log')).open('wb') as log:
            result=subprocess.run(cmd,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=300)
        text=(a.output/(name+'.log')).read_text(encoding='utf-8',errors='replace')
        record=dict(name=name,command=cmd,returncode=result.returncode,seconds=time.monotonic()-start)
        save(a.output/(name+'.json'),record)
        assert not result.returncode,name
        assert 'residentSummary executions=1000 worker=stable identities=fresh localOrigin=zero' in text,name
        assert 'terminalOwner=joined' in text and 'quarantined' not in text and 'shutdown failed' not in text,name
        samples=[dict(round=int(r),privateBytes=int(b),workingSet=int(w)) for r,b,w in
                 re.findall(r'residentMemory round=(\d+) privateBytes=(\d+) workingSet=(\d+)',text)]
        assert [s['round'] for s in samples]==list(range(100,1001,100)),name
        warm=samples[0]['privateBytes'];growth=max(s['privateBytes'] for s in samples)-warm
        record.update(samples=samples,privateMaxGrowthAfterWarmup=growth)
        save(a.output/(name+'.json'),record);assert growth<=growth_limit,(name,growth)
        verify();assert sha(exe)==binary
        return record
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
        cases=list(pool.map(run,[entry for entry in report['commands'] if entry['name'].startswith('resident-')]))
    assert len(cases)==12
    save(a.output/'report.json',dict(passed=True,cases=cases,executions=12000,successfulMcuBindings=24000,
         binarySha256=binary,privateGrowthLimitBytes=growth_limit,finalOwnerJoined=True,
         activeFirmwareLongSoak=False))
    print(json.dumps(dict(passed=True,output=str(a.output),executions=12000)))
if __name__=='__main__':main()
