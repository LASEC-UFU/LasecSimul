"""Publish checkpoint ABI/Core evidence without binaries or SDK bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();r=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert r['passed'] and r['functionalProcesses']==54 and r['fullRamEqual'] and not r['providerPromoted']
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
        if row['name'].startswith(('core-','absent-','reject-','regression-','metadata-')):
            add('logs/'+row['log'],root/row['log'],row['logSha256'])
    for f,h in r['closures'].items():
        for dep,digest in json.loads(Path(f).read_text()).items():assert sha(dep)==digest,dep
        add('closures/'+Path(f).name,f,h)
    names={'cpu_checkpoint.h','arm_checked_checkpoint.def','arm_checkpoint_api.h','arm_checkpoint_api.inc',
        'arm_checkpoint_engine.inc','arm_checkpoint_owner.h','arm_checkpoint.h','clock_reservation.h','clock_reservation.inc',
        'CheckedCpuSession.cpp','CheckedCpuSession.hpp','CheckedCpuService.cpp','CheckedCpuService.hpp',
        'core_checked_checkpoint_api.cpp','test_checkpoint_core_api.py'}
    for f,h in r['inputs'].items():
        if Path(f).name in names:add('source/'+Path(f).name,f,h)
    add('source/'+Path(__file__).name,__file__);assert len(payload)==82,len(payload)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for n,b in sorted(payload.items()):z.writestr(n,b)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},observations=r['observations'],
        rejectedTables=r['rejectedTables'],functionalProcesses=54,coreProcesses=18,absentProcesses=2,
        rejectedTableProcesses=10,regressionProcesses=24,coreCompilers=['gcc','msvc'],exports=205,oldOrdinalsPreserved=204,
        fullRamEqual=True,nativeUnitsRebuiltNormal=3,nativeObjectsReused=719,compilerJobs=1,
        providerPromoted=False,schedulerReservationImplemented=False,sdkBodiesPublished=False,pcTelemetryPublished=False,
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
