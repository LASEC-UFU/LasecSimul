"""Publish snapshot time evidence; exclude executables and compiler output.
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
    a=p.parse_args()
    root=a.campaign.resolve()
    report=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and not report['productionChanged']
    assert len(report['observations'])==6 and report['functionalProcesses']==12
    for group in ('inputs','artifacts'):
        for f,h in report[group].items():
            assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:
            assert sha(file)==expected
        body=Path(file).read_bytes()
        body.decode('utf-8')
        assert b'\0' not in body and name not in payload
        payload[name]=body

    for n in ('report.json','commands.json'):
        add(n,root/n)
    for row in report['commands']:
        assert sha(root/row['log'])==row['logSha256']
        if row['name']!='compile':
            add('logs/'+row['log'],root/row['log'],row['logSha256'])
    project=Path(__file__).resolve().parents[3]
    source=project/'engine/tests/cpu_checked_snapshot_time_client.c'
    add('source/'+source.name,source,report['inputs'][str(source)])
    runner=Path(__file__).with_name('test_snapshot_time_contract.py')
    add('source/'+runner.name,runner,report['inputs'][str(runner)])
    add('source/'+Path(__file__).name,__file__)
    a.output.mkdir(parents=True,exist_ok=False)
    archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,body in sorted(payload.items()):
            z.writestr(name,body)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),
        textEntries=len(payload),entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},
        functionalProcesses=12,expectedRollbackFailures=6,invalidRefusals=24,
        observations=report['observations'],productionChanged=False,nativeRebuilt=False,
        continuousReservationImplemented=False,sdkBodiesPublished=False,pcTelemetryPublished=False,
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':
    main()
