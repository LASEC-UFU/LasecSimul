# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare discrete admission with settled one-instruction execution in the real Scheduler."""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import ROOT, sha, save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without Python -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('core','native','prototype','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--rates',nargs='+',default=['0','1','1.5','2','2.5','3'])
    p.add_argument('--origins',nargs='+',default=['0','12345'])
    a=p.parse_args();core=json.loads(a.core.read_text());native=json.loads(a.native.read_text());proto=json.loads(a.prototype.read_text())
    assert core['passed'] and proto['passed'];verify(native)
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False)
    inputs={str(file.resolve()):sha(file) for file in (a.core,a.native,a.prototype,Path(__file__))};protected={};commands=[];runs=[]
    for name in ('test_service_api.py','test_context_retirement.py'):
        file=Path(__file__).with_name(name).resolve();inputs[str(file)]=sha(file)
    for group in ('inputs','protected','artifacts'):
        for file,digest in core[group].items():assert sha(file)==digest,file;protected[file]=digest
    env=dict(os.environ);env['PATH']=str(Path(native['sdkRoot'])/'bin')+';'+env['PATH'];env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for key in list(env):
        if key.startswith(('LQEMU_','LASECSIMUL_TEST_')):env.pop(key)
    fixture=ROOT/'engine/tests/fixtures/arm_mmio_first.S';inputs[str(fixture)]=sha(fixture)
    compile=list(next(row['command'] for row in proto['commands'] if row['name']=='compile-firmware-0'))
    compile[-3]=str(fixture);compile[-1]=str(out/'first.elf')
    binary=list(next(row['command'] for row in proto['commands'] if row['name']=='firmware-binary-0'))
    binary[-2:]=[str(out/'first.elf'),str(out/'first.bin')]
    for name,command in (('compile-first',compile),('binary-first',binary)):
        inputs[str(Path(command[0]).resolve())]=sha(command[0]);log=out/(name+'.log')
        with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=60)
        commands.append(dict(name=name,command=command,returncode=r.returncode,log=log.name,logSha256=sha(log)))
        save(out/'commands.json',commands);assert not r.returncode,log.read_text(errors='replace')
    for name in ('first.elf','first.bin'):protected[str(out/name)]=sha(out/name)
    for hz in (16000000,12000000):
      for variant in range(9):
        original=next(row['command'] for row in proto['commands'] if row['name']==f'{hz}-v{min(variant,7)}-exclusive-reference')
        descriptor,firmware=map(Path,original[2:4])
        assert sha(firmware)==proto['artifacts'][str(firmware.resolve())]
        assert sha(descriptor)==proto['inputs'][str(descriptor.resolve())]
        if variant==8:firmware=out/'first.bin'
        for file in (descriptor,firmware):inputs[str(file.resolve())]=sha(file)
        for origin in a.origins:
          for rate in a.rates:
            group=[]
            for mode in ('reference','admitted'):
                env['LASECSIMUL_LQEMU_DISCRETE_ADMISSION']='1' if mode=='admitted' else '0'
                name=f'{hz}-v{variant}-o{origin}-r{rate}-{mode}';log=out/(name+'.log')
                command=list(map(str,[core['test'],native['provider'],descriptor,firmware,hz,variant,rate,origin,mode]))
                with log.open('wb') as stream:r=subprocess.run(command,cwd=ROOT,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=40)
                commands.append(dict(name=name,command=command,cwd=str(ROOT),returncode=r.returncode,environment={k:v for k,v in env.items() if k.startswith('LASECSIMUL_LQEMU_')},log=log.name,logSha256=sha(log)))
                save(out/'commands.json',commands);body=log.read_text(errors='replace');assert not r.returncode,(name,body[-3000:])
                result=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('schedulerAdmission=')))
                assert result['passed'] and result['shutdownClean'] and result['admitted']==(mode=='admitted')
                assert 'quarantined' not in body and 'shutdown failed' not in body
                runs.append(dict(name=name,**result));group.append(result);save(out/'runs.json',runs)
            for key in ('events','observers','instructions','ramHex'):assert group[0][key]==group[1][key],(name,key)
            if len(runs)%32==0:print(json.dumps(dict(completed=len(runs))),flush=True)
    verify(native)
    for file,digest in {**inputs,**protected}.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,protected=protected,commands=commands,runs=runs,processes=len(runs),
        rates=a.rates,origins=a.origins,frequenciesHz=[16000000,12000000],patterns=9,quietObserversPerProcess=13,
        discreteSchedulerIntegrated=True,continuousSchedulerIntegrated=False,throughputMeasured=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=len(runs))))


if __name__=='__main__':main()
