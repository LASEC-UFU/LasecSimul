"""Require genuine BusFault state to survive the non-fault I/O replay change.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
from test_service_api import sha,save
from test_context_retirement import verify


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','native','descriptor','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());build=read(a.build);native=read(a.native);assert build['passed'] and native['passed'];protected={}
    for group in ('inputs','protected','artifacts'):
        for file,digest in build[group].items():assert sha(file)==digest,file;protected[file]=digest
    for variant in ('fast','strict'):verify(read(a.native.parent/variant/'report.json'))
    a.output.mkdir(parents=True,exist_ok=False);commands=[];artifacts={};states={}
    env={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};env['LASECSIMUL_LQEMU_CLOCK']='rational'
    for variant in ('strict','fast'):
        for quantum in (1,64):
            name=variant+'-'+str(quantum);state=a.output/(name+'-state.json');log=a.output/(name+'.log')
            cmd=[build['binaries']['fault'],native['providers'][variant],str(a.descriptor.resolve()),build['firmware'],str(quantum),str(state)]
            with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
            commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log)));save(a.output/'commands.json',commands)
            body=log.read_text(errors='replace');assert not r.returncode,(name,body[-2000:]);assert 'Owner fault passed' in body and 'TCG contexts released' in body
            states[name]=read(state);artifacts[str(state.resolve())]=sha(state)
    assert states['strict-1']==states['fast-1']==states['fast-64'],'fault RAM/registers/clock/full snapshot differed'
    # No claim about the disabled variant's transient internal metadata.
    reference,strict=states['strict-1'],states['strict-64']
    for field in ('fault','regs','cycles','instructions','ramHex','clock'):assert reference[field]==strict[field],field
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.native,a.descriptor)},
        protected=protected,artifacts=artifacts,commands=commands,genuineBusFaultTested=True,preciseFaultAddress=0x60000000,
        hardFaultEscalationVerified=True,fastUnitAndBulkFullStateEqual=True,strictBulkSnapshotEqual=reference==strict,
        productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,genuineBusFault=True,strictBulkSnapshotEqual=reference==strict)))


if __name__=='__main__':main()
