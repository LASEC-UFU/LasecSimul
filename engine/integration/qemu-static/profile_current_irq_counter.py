"""Sample current Core call latency separately from uninstrumented IRQ throughput.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
from native_packet_sdk import sha,save
from test_context_retirement import verify
from test_service_api import vc_environment

CALIBRATION=r'''
#include <windows.h>
#include <chrono>
#include <cstdio>
int main(){
    const DWORD_PTR previous=SetThreadAffinityMask(GetCurrentThread(),DWORD_PTR(1)<<4);if(!previous)return 1;
    long long sum=0;constexpr unsigned count=200000;
    for(unsigned i=0;i<count;++i){auto begin=std::chrono::steady_clock::now();auto end=std::chrono::steady_clock::now();
        sum+=std::chrono::duration_cast<std::chrono::nanoseconds>(end-begin).count();}
    if(!SetThreadAffinityMask(GetCurrentThread(),previous))return 2;
    std::printf("clockPair={\"nanoseconds\":%.6f,\"iterations\":%u,\"affinityRestored\":true}\n",double(sum)/count,count);
}
'''


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('native','build','benchmark','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();native=json.loads(a.native.read_text());verify(native)
    built=json.loads(a.build.read_text());fixture=json.loads(a.benchmark.read_text())
    assert built['passed'] and built['privateProfileUnits']==2 and built['profileStride']==67 and fixture['passed']
    for group in ('inputs','protected','artifacts'):
        for file,digest in built[group].items():assert sha(file)==digest,file
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(f.resolve()):sha(f) for f in (a.native,a.build,a.benchmark,Path(__file__))};artifacts={};commands=[]
    env=vc_environment();env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH']
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    def run(name,cmd):
        log=out/(name+'.log');cmd=list(map(str,cmd))
        with log.open('wb') as stream:r=subprocess.run(cmd,cwd=out,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=180)
        commands.append(dict(name=name,command=cmd,cwd=str(out),returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);body=log.read_text(encoding='utf-8');assert not r.returncode,(name,body[-2000:]);artifacts[str(log)]=sha(log);return body
    source=out/'calibration.cpp';source.write_bytes(CALIBRATION.encode());artifacts[str(source)]=sha(source)
    compile=list(next(row['command'] for row in built['commands'] if row['name']=='compile-benchmark'));compile[-1]=str(source)
    exe=out/'calibration.exe';compile=['/Fo'+str(out/'calibration.obj') if v.startswith('/Fo') else '/Fd'+str(out/'calibration.pdb') if v.startswith('/Fd') else v for v in compile]
    compile += ['/Fe'+str(exe)];compile.remove('-c');run('compile-calibration',compile);artifacts[str(exe)]=sha(exe)
    calibration=[]
    for index in range(5):
        body=run('calibration-'+str(index),[exe]);value=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('clockPair=')))
        assert value['affinityRestored'] and value['iterations']==200000 and 0<value['nanoseconds']<1000;calibration.append(value['nanoseconds'])
    floor=statistics.median(calibration)
    template=list(next(row['command'] for row in fixture['commands'] if row['name']=='0-exclusive-reference'))
    for file in template[2:4]:assert sha(file)==fixture['protected'][file];inputs[file]=sha(file)
    template[0]=built['binaries']['profiled'];template[1]=native['provider'];rows=[]
    for repeat in range(3):
        for backend in ('exclusive','service'):
            body=run('profile-'+str(repeat)+'-'+backend,[*template[:10],backend])
            bench=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
            phases=[json.loads(line.split('=',1)[1]) for line in body.splitlines() if line.startswith('checkedPhaseProfile=')]
            assert bench['passed'] and bench['interrupts']==10000 and bench['affinityRestored'] and bench['shutdownCompleted'] and phases
            combined={}
            for key in phases[0]:
                calls=sum(row[key]['calls'] for row in phases);samples=sum(row[key]['samples'] for row in phases);ns=sum(row[key]['sampleNs'] for row in phases)
                average=ns/samples if samples else 0
                combined[key]=dict(calls=calls,samples=samples,meanSampleNs=average,calibratedMeanNs=max(0,average-floor),estimatedTotalNs=max(0,average-floor)*calls)
            assert combined['pump']['calls']>10000 and combined['run']['calls']>10000 and combined['run']['samples']>100
            rows.append(dict(repeat=repeat,backend=backend,phases=combined,counterShareOfPump=combined['cycles']['estimatedTotalNs']/combined['pump']['estimatedTotalNs']))
    for file,digest in {**inputs,**artifacts}.items():assert sha(file)==digest,file
    verify(native)
    summary={backend:{key:statistics.median(row['phases'][key]['calibratedMeanNs'] for row in rows if row['backend']==backend) for key in ('pump','run','cycles','account','idle')} for backend in ('exclusive','service')}
    save(out/'report.json',dict(passed=True,inputs=inputs,artifacts=artifacts,commands=commands,rows=rows,summary=summary,
        calibrationNs=calibration,medianClockPairNs=floor,functionalProcesses=6,profileStride=67,latencyEstimatesOnly=True,
        throughputAcceptance=False,samplesIncludeWarmup=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,medianClockPairNs=floor,summary=summary)))


if __name__=='__main__':main()
