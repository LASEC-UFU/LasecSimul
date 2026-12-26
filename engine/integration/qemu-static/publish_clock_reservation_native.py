"""Publish the private clock reservation experiment, text and own sources only.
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
    p.add_argument('--campaign',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve()
    report=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and not report['productionChanged'] and not report['candidatePromoted']
    assert len(report['observations'])==3 and len(report['negativeControls'])==5
    assert report['functionalProcesses']==11 and report['refusalsPerNormalProcess']==44
    for group in ('inputs','generated','artifacts'):
        for f,h in report[group].items():assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:assert sha(file)==expected
        body=Path(file).read_bytes();body.decode('utf-8')
        assert b'\0' not in body and name not in payload
        payload[name]=body

    for n in ('report.json','commands.json'):add(n,root/n)
    for row in report['commands']:
        assert sha(root/row['log'])==row['logSha256']
        if row['name'].startswith(('normal-','load-regression-','negative-')):
            add('logs/'+row['log'],root/row['log'],row['logSha256'])
    for variant in ('normal','drop-own','drop-phase','drop-freeze','drop-token','drop-cancel'):
        f=root/(variant+'-closure.json')
        closure=json.loads(f.read_text(encoding='utf-8'))
        for path,h in closure.items():assert sha(path)==h,path
        add('closures/'+f.name,f)
    for f,h in report['inputs'].items():
        if Path(f).name in ('clock_reservation.h','clock_reservation.inc','tcg-clock-reservation-hook.inc',
                'cpu_checked_clock_reservation_client.c','cpu_checked_snapshot_time_client.c','test_clock_reservation_native.py'):
            add('source/'+Path(f).name,f,h)
    add('source/'+Path(__file__).name,__file__)
    assert len(payload)==26
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,body in sorted(payload.items()):z.writestr(name,body)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},
        observations=report['observations'],negativeControls=report['negativeControls'],functionalProcesses=11,
        normalReservationProcesses=3,loadRegressionProcesses=3,negativeProcesses=5,refusalsPerNormalProcess=44,
        nativeUnitsRebuiltPerVariant=1,nativeUnitsReusedPerVariant=report['nativeUnitsReusedPerVariant'],variants=6,
        compilerJobs=1,productionChanged=False,candidatePromoted=False,continuousReservationImplemented=False,
        sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
