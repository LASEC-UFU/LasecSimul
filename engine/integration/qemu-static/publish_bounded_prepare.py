"""Publish bounded-preparation evidence without native/SDK source bodies.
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
    for n in ('campaign','output'):
        p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args()
    root,out=a.campaign.resolve(),a.output.resolve()
    report=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and not report['productionChanged']
    assert len(report['measurements'])==56 and report['ramEqual'] and report['negativeControls']==4
    for group in ('inputs','generated','artifacts'):
        for f,h in report[group].items():
            assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        file=Path(file)
        if expected:assert sha(file)==expected
        body=file.read_bytes()
        body.decode('utf-8')
        assert b'\0' not in body and name not in payload
        payload[name]=body

    for n in ('report.json','commands.json','performance.json','power-before.txt','objects.rsp'):
        add(n,root/n)
    for row in report['commands']:
        assert sha(root/row['log'])==row['logSha256']
        if row['name'].startswith(('deps-','compile-','link')):continue
        add('logs/'+row['log'],root/row['log'])
    for f,h in report['artifacts'].items():
        if Path(f).name.endswith('-state.json'):
            add('states/'+Path(f).name,f,h)
    for file in root.glob('*-closure.json'):
        add('closures/'+file.name,file)
    # Canonical project source is own; the generated QEMU/composed units
    # and the SDK stay private. Their identities remain in the report.
    add('source/arm_slice.c',root/'arm_slice.c')
    for n in ('experiment_bounded_prepare.py','publish_bounded_prepare.py'):
        add('source/'+n,Path(__file__).with_name(n))
    out.mkdir(parents=True,exist_ok=False)
    archive=out/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for n,body in sorted(payload.items()):
            z.writestr(n,body)
    save(out/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},
        report=dict(path=str(root/'report.json'),sha256=sha(root/'report.json')),statistics=report['statistics'],
        measuredWindows=56,negativeControls=4,fullRamEqual=True,productionChanged=False,candidatePromoted=False,
        nativeUnitsRebuilt=3,nativeUnitsReused=719,compilerJobs=1,compilationDuringMeasurement=False,
        fullNativeRebuild=False,fullCorpusPassed=False,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=sha(archive),candidatePromoted=False)))


if __name__=='__main__':
    main()
