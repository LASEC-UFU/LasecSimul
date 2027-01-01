"""Reject stale deadlines and omitted syndrome preservation without masking state.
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
    for name in ('build','native','reference','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();read=lambda f:json.loads(Path(f).read_text());build=read(a.build);native=read(a.native);reference=read(a.reference);protected={}
    for report in (build,reference):
        assert report['passed']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file;protected[file]=digest
    for variant in ('fast','strict'):verify(read(a.native.parent/variant/'report.json'))
    baseline=next(row['candidate'] for row in reference['functional'] if row['backend']=='exclusive');expected=read(baseline['command'][-1])
    trace=[x for x in Path(baseline['log']).read_text().splitlines() if x.startswith('irqMmio=')]
    a.output.mkdir(parents=True,exist_ok=False);commands=[];controls=[];artifacts={}
    baseenv={k:v for k,v in os.environ.items() if not k.startswith(('LQEMU','LASECSIMUL_LQEMU'))};baseenv.update(reference['environment'])
    for name,variant in (('no-write-invalidation','fast'),('no-syndrome-preservation','strict')):
        env=baseenv.copy()
        if variant=='fast':env['LQEMU_TEST_DOMAIN_SKIP_WRITE_INVALIDATION']='1'
        state=a.output/(name+'-state.json');log=a.output/(name+'.log');cmd=[build['binaries']['domain'],native['providers'][variant],*baseline['command'][2:4],'100','100','64','4','1',str(state)]
        with log.open('wb') as stream:r=subprocess.run(cmd,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=100)
        commands.append(dict(name=name,command=cmd,returncode=r.returncode,log=str(log.resolve()),sha256=sha(log),settings={k:v for k,v in env.items() if k.startswith(('LQEMU','LASECSIMUL_LQEMU'))}));save(a.output/'commands.json',commands)
        body=log.read_text(errors='replace');assert 'TCG contexts released' in body,name
        if variant=='fast':
            assert r.returncode==1 and 'before==warm/10000-1' in body,(r.returncode,body[-2000:])
            controls.append(dict(name=name,detected=True,cleanShutdown=True,missingIrqCountRejected=True))
        else:
            assert not r.returncode,(name,body[-2000:]);value=read(state)
            for field in ('warmRamHex','endRamHex','ramBase','ramBytes','warmupNs','endNs'):assert value[field]==expected[field],field
            differences={}
            for phase in ('warmCpu','endCpu'):
                for field in ('regs','clock','logicalCycles','fullSnapshotAvailable'):assert value[phase][field]==expected[phase][field],(phase,field)
                left,right=map(bytes.fromhex,(expected[phase]['fullSnapshotHex'],value[phase]['fullSnapshotHex']));assert len(left)==len(right)
                differences[phase]=[i for i,(a,b) in enumerate(zip(left,right)) if a!=b];assert differences[phase]
            assert [x for x in body.splitlines() if x.startswith('irqMmio=')]==trace
            artifacts[str(state.resolve())]=sha(state);controls.append(dict(name=name,detected=True,cleanShutdown=True,
                completeSnapshotMismatch=True,ramRegistersClockAndMmioEqual=True,differences=differences))
    for file,digest in protected.items():assert sha(file)==digest,file
    save(a.output/'report.json',dict(passed=True,inputs={str(f.resolve()):sha(f) for f in (Path(__file__),a.build,a.native,a.reference)},
        protected=protected,artifacts=artifacts,commands=commands,negativeControls=controls,productionPromotion=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,negativeControls=2)))


if __name__=='__main__':main()
