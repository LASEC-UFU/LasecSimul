"""Repeat short real IRQ runs to expose nondeterministic startup timing.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_context_retirement import verify
from test_service_api import sha,save


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','native','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--runs',type=int,default=40)
    a=p.parse_args();assert 1<=a.runs<=100
    build=json.loads(a.build.read_text());native=json.loads(a.native.read_text());ref=json.loads(a.reference.read_text())
    assert build['passed'] and native['passed'];verify(json.loads((a.native.parent/'fast/report.json').read_text()))
    for file,digest in build['artifacts'].items():assert sha(file)==digest,file
    template=next(row['command'] for row in ref['commands'] if row['name']=='0-exclusive-reference')
    inputs={str(file.resolve()):sha(file) for file in (a.build,a.native,a.reference,Path(__file__),Path(template[2]),Path(template[3]))}
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);commands=[]
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))}
    env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1',LQEMU_TEST_VERIFY_LIVE_ACCOUNT='1')
    for index in range(a.runs):
        command=[build['binaries']['benchmark'],native['providers']['fast'],*template[2:4],'1','1',*template[6:10],'exclusive'];log=out/(str(index)+'.log')
        with log.open('wb') as stream:result=subprocess.run(command,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=30)
        row=dict(command=command,returncode=result.returncode,log=str(log),sha256=sha(log));commands.append(row);save(out/'commands.json',commands)
        body=log.read_text(encoding='utf-8',errors='replace');assert not result.returncode,(index,body[-2500:])
        state=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
        assert state['passed'] and state['interrupts']==100 and state['warmupNs']==state['measuredVirtualNs']==1000000 and state['shutdownCompleted'] and state['affinityRestored']
    for file,digest in inputs.items():assert sha(file)==digest,file
    save(out/'report.json',dict(passed=True,inputs=inputs,commands=commands,processes=a.runs,diagnosticCounterClockCompared=True,throughputEvidence=False,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,processes=a.runs,diagnosticOnly=True)))


if __name__=='__main__':main()
