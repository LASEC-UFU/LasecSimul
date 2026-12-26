"""Publish causal replay records without native binaries or SDK source bodies.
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
    assert r['passed'] and r['functionalProcesses']==72 and r['causalProcesses']==18 and r['regressionProcesses']==54
    assert r['byteExactTraces'] and r['guestConsumesRamProducer'] and not r['providerPromoted']
    assert len(r['decoderControls'])==9 and all(c['detected'] for c in r['decoderControls'])
    for group in ('inputs','generated','artifacts','closures','reusedObjects'):
        for f,h in r[group].items():assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:assert sha(file)==expected
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        payload[name]=data

    add('report.json',root/'report.json')
    for row in r['commands']:
        if row['name'].startswith(('causal-','regression-')):
            f=Path(row['log']);add('logs/'+f.name,f,r['artifacts'][str(f)])
    for hz in (12000000,16000000,168000000):
        f=root/('decoded-trace-'+str(hz)+'.json');add('traces/'+f.name,f,r['artifacts'][str(f)])
    for f,h in r['inputs'].items():
        if Path(f).name in ('core_checked_causal_inputs.cpp','test_causal_inputs.py'):
            add('source/'+Path(f).name,f,h)
    add('source/'+Path(__file__).name,__file__);assert len(payload)==79,len(payload)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},functionalProcesses=72,causalProcesses=18,regressionProcesses=54,
        observations=r['observations'],decoderControls=r['decoderControls'],traceRecordsPerProcess=393,coreCompilers=['gcc','msvc'],
        byteExactTraces=True,guestConsumesRamProducer=True,fullRamAtProducerObserversAndFinal=True,
        coreObjectsRebuiltPerCompiler=1,coreObjectsReusedPerCompiler=3,compilerJobs=1,nativeRebuild=False,
        providerPromoted=False,actualDmaPeripheralTested=False,continuousBatchReservationImplemented=False,
        sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
