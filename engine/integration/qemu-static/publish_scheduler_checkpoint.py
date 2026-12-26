"""Publish bounded Scheduler checkpoint evidence; omit binaries and SDK bodies.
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
    assert r['passed'] and r['functionalProcesses']==76 and r['fullRamEqual'] and not r['providerPromoted']
    assert (r['fenceProcesses'],r['regressionProcesses'],r['ownerRetentionProcesses'],r['mutationProcesses'])==(54,18,2,2)
    for group in ('inputs','generated','artifacts','closures'):
        for f,h in r[group].items():assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:assert sha(file)==expected
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        payload[name]=data

    add('report.json',root/'report.json')
    for row in r['commands']:
        if row['name'].startswith(('fence-','regression-','mutation-','owner-retention-')):
            f=Path(row['log']);add('logs/'+f.name,f,r['artifacts'][str(f)])
    names={'Scheduler.hpp','Scheduler.cpp','EventQueue.hpp','SparseSet.hpp',
           'CheckedCpuSession.hpp','CheckedCpuSession.cpp','CheckedCpuService.hpp','CheckedCpuService.cpp',
           'core_checked_scheduler_checkpoint.cpp','test_scheduler_checkpoint.py','SchedulerOwnerRetentionTest.cpp'}
    project=Path(__file__).resolve().parents[3]
    seen=set()
    for group in ('inputs','closures'):
        for f,h in r[group].items():
            path=Path(f).resolve()
            if path.name in names and path.is_relative_to(project) and path not in seen:
                add('source/'+path.relative_to(project).as_posix(),path,h);seen.add(path)
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},functionalProcesses=r['functionalProcesses'],
        fenceProcesses=r['fenceProcesses'],regressionProcesses=r['regressionProcesses'],
        ownerRetentionProcesses=r['ownerRetentionProcesses'],mutationProcesses=r['mutationProcesses'],mutations=r['mutations'],
        observations=r['observations'],coreCompilers=['gcc','msvc'],fullRamEqual=True,compilerJobs=1,
        nativeRebuild=False,providerPromoted=False,automaticProductSpeculation=False,
        continuousBatchReservationImplemented=False,sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
