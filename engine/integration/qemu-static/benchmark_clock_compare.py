"""Four-composition IRQ100k comparison after all compilation and regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from test_context_retirement import verify
from test_service_api import ROOT,sha,save


def main():
    if not __debug__:raise SystemExit('verification requires Python without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('before-benchmark','core','native-before','native-after','hal','output'):p.add_argument('--'+key,type=Path,required=True)
    a=p.parse_args()
    for key in ('before_benchmark','core','native_before','native_after','hal','output'):setattr(a,key,getattr(a,key).resolve())
    inputs={str(Path(__file__).resolve()):sha(__file__)}
    before,core,old,new,hal=[json.loads(getattr(a,k).read_text(encoding='utf-8')) for k in ('before_benchmark','core','native_before','native_after','hal')]
    assert all(r['passed'] for r in (before,core,old,new,hal));verify(old);verify(new)
    assert before['providerSha256']==old['providerSha256'] and core['providerSha256']==new['providerSha256']==hal['providerSha256']
    assert core['normalizedCommonObjects']==80 and len(hal['cases'])==67
    protected={str(getattr(a,k)):sha(getattr(a,k)) for k in ('before_benchmark','core','native_before','native_after','hal')}
    for record,groups in ((before,('inputs',)),(core,('inputs','protected','artifacts','tools')),(hal,('inputs','artifacts'))):
        for group in groups:
            for name,digest in record[group].items():assert sha(name)==digest,name;protected[name]=digest
    old_exe=a.before_benchmark.parent/'benchmark.exe';new_exe=Path(core['benchmark'])
    assert sha(old_exe)==before['binarySha256'] and sha(new_exe)==core['artifacts'][str(new_exe)]
    protected[str(old_exe)]=sha(old_exe);protected[str(new_exe)]=sha(new_exe)
    for name,digest in before['firmwareSha256'].items():
        path=a.before_benchmark.parent/name;assert sha(path)==digest;protected[str(path)]=digest
    template=next(c['command'] for c in before['commands'] if c['name']=='measured-0-100000');assert template[-2]=='0' and template[4:8]==['100','100','100000','0']
    env=dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    out=a.output;out.mkdir(parents=True,exist_ok=False);commands=[];rows=[]
    def run(name,cmd,expected=0):
        r=subprocess.run(cmd,cwd=ROOT,env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=120)
        path=out/(name+'.log');path.write_bytes(r.stdout);commands.append(dict(name=name,command=cmd,returncode=r.returncode,expectedReturncode=expected,
            log=path.name,logSha256=sha(path),environment={k:v for k,v in env.items() if k.startswith('LASECSIMUL_LQEMU_')}))
        save(out/'commands.json',commands);assert r.returncode==expected,(name,r.stdout[-2000:].decode(errors='replace'));return r.stdout.decode(errors='replace')
    negative=list(template);negative[0]=str(new_exe);negative[1]=new['provider'];negative[3]=str(a.before_benchmark.parent/'firmware-100000-broken.elf')
    text=run('counter-negative',negative,1);assert 'before==warmup/(1000000000/hz)-1' in text
    power=subprocess.check_output(['powercfg','/getactivescheme']);save(out/'host.json',dict(powerScheme=power.decode(errors='replace'),ownerCpu=4,logicalCpus=os.cpu_count()))
    variants=[('old','old'),('old','new'),('new','old'),('new','new')]
    for repeat in range(14):
        order=variants if repeat%2==0 else list(reversed(variants))
        for host,provider in order:
            cmd=list(template);cmd[0]=str(old_exe if host=='old' else new_exe);cmd[1]=old['provider'] if provider=='old' else new['provider']
            name=f'{repeat}-core-{host}-native-{provider}';text=run(name,cmd)
            v=json.loads(next(line.split('=',1)[1] for line in text.splitlines() if line.startswith('checkedIrqBench=')))
            assert v['passed'] and v['interrupts']==10000 and v['affinityRestored'] and not v['profileEnabled'] and v['requestedFactor']==0
            rows.append(dict(name=name,repeat=repeat,core=host,native=provider,**v));save(out/'runs.json',rows)
    assert subprocess.check_output(['powercfg','/getactivescheme'])==power
    verify(old);verify(new)
    for path,digest in protected.items():assert sha(path)==digest,path
    for path,digest in inputs.items():assert sha(path)==digest,path
    medians={str(block):{host+'-'+provider:statistics.median(r['achievedFactor'] for r in rows if r['repeat']//7==block and r['core']==host and r['native']==provider)
        for host,provider in variants} for block in (0,1)}
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,rows=rows,medians=medians,
        compositions=4,windows=56,grantsChanged=False,profilingInMeasuredRuns=False,hostFrequencyControlled=False,
        nativeChangesIncludePriorZeroCycleShortcut=True,historicalRegressionResolved=False,globalSpeedAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,windows=56,medians=medians,output=str(out))))


if __name__=='__main__':main()
