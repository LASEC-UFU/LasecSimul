"""Publish cooperative probe cancellation without SDK or binary payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from native_packet_sdk import sha, save
from test_causal_inputs import decode_trace


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();root=a.campaign.resolve();r=json.loads((root/'report.json').read_text(encoding='utf-8'))
    assert r['passed'] and r['functionalProcesses']==138 and r['pollUnitProcesses']==2 and r['pollProcesses']==42
    assert r['priorCausalTracesEqual'] and r['byteExactTraces'] and not r['atomicAcceptanceImplemented']
    assert len(r['mutations'])==4 and all(m['detected'] for m in r['mutations'])
    for label in ('gcc','msvc'):
        assert sum(Path(f).parent.name==label for f in r['reusedObjects'])==r['coreObjectsReusedPerCompiler']
    for group in ('inputs','generated','artifacts','closures','reusedObjects'):
        for f,h in r[group].items():assert sha(f)==h,f
    payload={}

    def add(name,file,expected=None):
        if expected is not None:assert sha(file)==expected
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        payload[name]=data

    add('report.json',root/'report.json')
    for row in r['commands']:
        if row['name'].startswith(('frontier-','retention-','interrupt-','preempt-','poll-','causal-','fence-','mutation-')):
            f=Path(row['log']);add('logs/'+f.name,f,r['artifacts'][str(f)])
    for hz in (12000000,16000000,168000000):
        f=root/('decoded-trace-'+str(hz)+'.json');add('traces/'+f.name,f,r['artifacts'][str(f)])
        trace=root/('gcc-'+str(hz)+'-preempt-baseline.trace');assert sha(trace)==r['artifacts'][str(trace)]
        poll=root/('gcc-'+str(hz)+'-poll-baseline.trace');assert sha(poll)==r['artifacts'][str(poll)]
        assert poll.read_bytes()==trace.read_bytes()
        payload['traces/decoded-preemption-poll-'+str(hz)+'.json']=(json.dumps(decode_trace(trace.read_bytes(),hz),indent=2)+'\n').encode()
    project=Path(__file__).resolve().parents[3];seen=set()
    names={'Scheduler.cpp','Scheduler.hpp','CheckedCpuSession.cpp','CheckedCpuSession.hpp','CheckedCpuService.cpp','CheckedCpuService.hpp',
           'SchedulerSpeculationFrontierTest.cpp','SchedulerSpeculationInterruptTest.cpp','SchedulerSpeculationPollTest.cpp','SchedulerOwnerRetentionTest.cpp',
           'core_checked_scheduler_checkpoint.cpp','core_checked_causal_inputs.cpp','test_causal_inputs.py','test_speculation_frontier.py'}
    for group in ('inputs','closures'):
        for f,h in r[group].items():
            path=Path(f).resolve()
            if path.name in names and path.is_relative_to(project) and path not in seen:
                add('source/'+path.relative_to(project).as_posix(),path,h);seen.add(path)
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__);assert len(payload)==160,len(payload)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,data in sorted(payload.items()):z.writestr(name,data)
    save(a.output/'manifesto.json',dict(passed=True,archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={n:hashlib.sha256(b).hexdigest() for n,b in payload.items()},functionalProcesses=138,
        frontierProcesses=2,frontierScenariosPerCompiler=16,retentionProcesses=2,interruptProcesses=2,
        pollUnitProcesses=2,pollScenariosPerCompiler=11,pollProcesses=42,causalProcesses=18,preemptionProcesses=12,fenceProcesses=54,mutationProcesses=4,
        mutations=r['mutations'],polling=r['polling'],coreCompilers=['gcc','msvc'],pollMatchesPreemptionReference=True,
        byteExactTraces=True,priorCausalTracesEqual=True,coreObjectsRebuiltPerCompiler=r['coreObjectsRebuiltPerCompiler'],
        coreObjectsReusedPerCompiler=r['coreObjectsReusedPerCompiler'],compilerJobs=1,nativeRebuild=False,
        providerPromoted=False,automaticProductSpeculation=False,atomicAcceptanceImplemented=False,continuousBatchReservationImplemented=False,
        sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))


if __name__=='__main__':main()
