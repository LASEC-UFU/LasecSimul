"""Validate minimal accounting before timing the unchanged IRQ100k workload.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
from test_context_retirement import verify
from test_service_api import sha,save


def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();native=read(root/'native-v1/report.json');assert native['passed']
    for name in native['providers']:verify(read(root/'native-v1'/name/'report.json'))
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[];accepted={};runner=Path(__file__).with_name('test_irq_run_account.py')
    inputs={str(file.resolve()):sha(file) for file in (a.reference,Path(__file__),runner,root/'native-v1/report.json')}
    def run(name,command,expected=0,env=None):
        log=out/(name+'.log');command=list(map(str,command))
        with log.open('wb') as stream:r=subprocess.run(command,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=600)
        commands.append(dict(name=name,command=command,returncode=r.returncode,expected=expected,log=str(log),sha256=sha(log)));save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert r.returncode==expected,(name,body[-2500:]);return body
    def campaign(name,extra):
        run(name,[sys.executable,'-B',runner,'--build',root/'candidate-v1/report.json','--baseline',root/'baseline-v1/report.json',
            '--reference',a.reference.resolve(),'--provider',native['providers']['fast'],'--output',out/name,*extra])
        accepted[name]=dict(report=str(out/name/'report.json'),sha256=sha(out/name/'report.json'))
    campaign('verified',['--functional-only','--verify-receipt'])
    template=next(row['command'] for row in read(a.reference)['commands'] if row['name']=='0-exclusive-reference')
    build=read(root/'candidate-v1/report.json');env={key:value for key,value in os.environ.items() if not key.startswith(('LQEMU','LASECSIMUL_LQEMU'))}
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    body=run('corrupt-counter',[build['binaries']['benchmark'],native['providers']['corrupt'],*template[2:10],'exclusive'],1,env)
    marker='checked CPU counter diverged';assert marker in body
    campaign('paired',[])
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,accepted=accepted,negativeControls=[dict(name='corrupt-counter',detected=True,marker=marker)],
        measuredWindows=28,functionalWindows=8,registerSnapshotsCompared=True,fullRamMmioCompared=True,
        productionPromotion=False,irqThroughputMeasured=True,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,statistics=read(out/'paired/report.json')['statistics'])))


if __name__=='__main__':main()
