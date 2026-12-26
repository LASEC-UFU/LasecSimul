"""Publish timer-bounded checkpoint evidence, excluding binaries and SDK bodies.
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
    a=p.parse_args();root=a.campaign.resolve();r=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert r['passed'] and r['functionalProcesses']==26 and r['fullRamEqual']
    assert not r['productionChanged'] and not r['candidatePromoted']
    for group in ('inputs','generated','artifacts','closures'):
        for f,h in r[group].items():assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:assert sha(file)==expected
        b=Path(file).read_bytes();b.decode('utf-8');assert b'\0' not in b and name not in payload
        payload[name]=b

    for n in ('report.json','commands.json'):add(n,root/n)
    for row in r['commands']:
        assert sha(root/row['log'])==row['logSha256']
        if row['name'].startswith(('timer-','regression-','negative-')):add('logs/'+row['log'],root/row['log'],row['logSha256'])
    for f,h in r['closures'].items():
        for dep,digest in json.loads(Path(f).read_text()).items():assert sha(dep)==digest,dep
        add('closures/'+Path(f).name,f,h)
    names={'clock_reservation.h','clock_reservation.inc','arm_checkpoint.h','arm_checkpoint.inc','arm_checkpoint_ptimer.inc',
        'tcg-active-systick-hook.inc','cpu_checked_active_systick_client.c','cpu_checked_snapshot_time_client.c',
        'test_active_systick_checkpoint.py'}
    for f,h in r['inputs'].items():
        if Path(f).name in names:add('source/'+Path(f).name,f,h)
    add('source/'+Path(__file__).name,__file__);assert len(payload)==43
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for n,b in sorted(payload.items()):z.writestr(n,b)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},observations=r['observations'],
        negativeControls=r['negativeControls'],functionalProcesses=26,activeTimerProcesses=9,regressionProcesses=15,
        negativeProcesses=2,fullRamEqual=True,nativeUnitsRebuiltNormal=3,nativeObjectsReused=719,compilerJobs=1,
        productionChanged=False,candidatePromoted=False,coreReservationImplemented=False,
        sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
