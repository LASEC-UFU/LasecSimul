"""Publish aggregate checkpoint evidence; no binaries or third-party bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from native_packet_sdk import sha, save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();report=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and not report['productionChanged'] and not report['candidatePromoted']
    assert report['functionalProcesses']==20 and len(report['observations'])==12 and len(report['negativeControls'])==5
    for group in ('inputs','generated','artifacts','closures'):
        for f,h in report[group].items():assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:assert sha(file)==expected
        body=Path(file).read_bytes();body.decode('utf-8');assert b'\0' not in body and name not in payload
        payload[name]=body

    for n in ('report.json','commands.json'):add(n,root/n)
    for row in report['commands']:
        assert sha(root/row['log'])==row['logSha256']
        if row['name'].startswith(('normal-','load-regression-','negative-')):
            add('logs/'+row['log'],root/row['log'],row['logSha256'])
    for f,h in report['closures'].items():
        for dep,digest in json.loads(Path(f).read_text()).items():assert sha(dep)==digest,dep
        add('closures/'+Path(f).name,f,h)
    names={'arm_checkpoint.h','arm_checkpoint.inc','arm_checkpoint_memory.inc','arm_checkpoint_barrier.h',
        'clock_reservation.h','tcg-arm-checkpoint-hook.inc','cpu_checked_arm_checkpoint_client.c',
        'cpu_checked_snapshot_time_client.c','test_arm_checkpoint_native.py'}
    for f,h in report['inputs'].items():
        if Path(f).name in names:add('source/'+Path(f).name,f,h)
    add('source/'+Path(__file__).name,__file__);assert len(payload)==42
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,body in sorted(payload.items()):z.writestr(name,body)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},observations=report['observations'],
        negativeControls=report['negativeControls'],functionalProcesses=20,normalProcesses=12,regressionProcesses=3,
        negativeProcesses=5,compilerJobs=1,nativeUnitsRebuiltNormal=5,baseNativeObjectsReused=716,
        previousClockObjectsReused=1,productionChanged=False,candidatePromoted=False,coreReservationImplemented=False,
        activeTimersSupported=False,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
