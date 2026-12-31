"""Require the real Core to reject a corrupted aggregated live counter.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','native','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();build=json.loads(a.build.read_text());native=json.loads(a.native.read_text());ref=json.loads(a.reference.read_text())
    assert build['passed'] and build['negativeOnly'] and native['passed']
    for group in ('inputs','protected','artifacts'):
        for file,digest in build[group].items():assert sha(file)==digest,file
    inputs={str(file.resolve()):sha(file) for file in (a.build,a.native,a.reference,Path(__file__))}
    out=a.output.resolve();out.mkdir(parents=True,exist_ok=False);log=out/'counter-control.log'
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env.update(LASECSIMUL_LQEMU_CLOCK='rational',LASECSIMUL_LQEMU_IDLE_HORIZON='1',LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    template=next(row['command'] for row in ref['commands'] if row['name']=='0-exclusive-reference')
    command=[build['binary'],native['providers']['fast'],*template[2:10],'exclusive']
    with log.open('wb') as stream:result=subprocess.run(command,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
    body=log.read_text(encoding='utf-8',errors='replace');assert result.returncode==1 and 'checked CPU counter diverged' in body,body[-2000:]
    save(out/'report.json',dict(passed=True,inputs=inputs,command=command,returncode=result.returncode,log=str(log),sha256=sha(log),negativeDetected=True,marker='checked CPU counter diverged',productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,corruptedCounterDetected=True)))


if __name__=='__main__':main()
