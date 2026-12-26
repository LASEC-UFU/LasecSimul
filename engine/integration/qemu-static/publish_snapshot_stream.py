"""Publish a private snapshot stream experiment with full state/RAM evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save
from run_checkpoint_cost import differences
from test_context_retirement import verify
from test_service_api import ROOT


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','functional','performance','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();paths={name:getattr(a,name).resolve() for name in ('build','functional','performance')}
    reports={name:json.loads(file.read_text()) for name,file in paths.items()}
    build,functional,performance=(reports[name] for name in ('build','functional','performance'))
    paths['baseline']=Path(build['nativeReport']);reports['baseline']=json.loads(paths['baseline'].read_text())
    reference=next(Path(f) for f in functional['inputs'] if Path(f).parent.name=='functional-v2')
    assert sha(reference)==functional['inputs'][str(reference)]
    paths['reference_functional']=reference;reports['reference_functional']=json.loads(reference.read_text())
    assert all(r['passed'] for r in reports.values());verify(reports['baseline'])
    assert functional['functionalProcesses']==470 and functional['negativeControls']==2
    assert functional['errorContractProcesses']==146 and functional['errorKindsPerProcess']==2
    assert performance['measuredWindows']==300 and performance['matchedTriples']==100 and performance['profileProcesses']==24
    assert build['nativeUnitsRebuiltPerProvider']==1 and build['nativeUnitsReusedPerProvider']==721
    assert build['fastHasNoDiagnosticCheck'] and build['metadata']['fast']==build['metadata']['reference']
    for report in reports.values():
        for group in ('inputs','generated','artifacts','closures','protected','reusedObjects'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    before=next(Path(f) for f in build['inputs'] if Path(f).name=='arm_snapshot.c.before')
    source=ROOT/'engine/cpu/tcg/arm_snapshot.c';assert sha(source)==sha(before),'product snapshot changed during private experiment'
    cost_file=next(Path(f) for f in performance['inputs'] if Path(f).parent.name=='cost-v1')
    cost=json.loads(cost_file.read_text());assert cost['passed']
    for row in performance['windows']:
        expected=json.loads(Path(cost['references']['168000000-'+str(row['units'])]['file']).read_text())
        assert not differences(expected['state'],json.loads(Path(row['state']).read_text()),bytes.fromhex(expected['ramSnapshotsHex']),Path(row['ram']).read_bytes()),row['name']
    data={};ram={}
    def add(name,file,digest=None):
        raw=Path(file).read_bytes();raw.decode('utf-8');assert b'\0' not in raw and name not in data
        if digest:assert hashlib.sha256(raw).hexdigest()==digest,file
        data[name]=raw
    for name,file in paths.items():add('reports/'+name+'.json',file)
    for label in ('functional','performance','reference_functional'):
        report=reports[label]
        for row in report['commands']:
            if row['name'].startswith('compile-'):continue
            log=Path(row['log']);add(label+'/logs/'+log.name,log,report['artifacts'][str(log)])
        for file,digest in report['artifacts'].items():
            file=Path(file)
            if file.suffix=='.json':add(label+'/states/'+file.name,file,digest)
            elif file.suffix=='.ram':
                raw=file.read_bytes();assert hashlib.sha256(raw).hexdigest()==digest and len(raw) in (131072,262144)
                name='ram/'+digest+'.hex'
                if digest not in ram:
                    assert name not in data;data[name]=(raw.hex()+'\n').encode('ascii');ram[digest]=dict(entry=name,bytes=len(raw))
    for row in cost['references'].values():add('reference/'+Path(row['file']).name,row['file'],row['sha256'])
    for file,digest in build['generated'].items():
        file=Path(file)
        if file.suffix in ('.c','.h','.inc'):add('private-source/'+file.resolve().relative_to(a.build.parent.resolve()).as_posix(),file,digest)
    add('source/baseline-arm_snapshot.c',before)
    for name in ('probe_snapshot_stream.py','test_snapshot_stream.py','measure_nvic_snapshot.py','build_single_capture.py',
                 'publish_snapshot_stream.py','verify_stream_evidence.py','run_checkpoint_cost.py'):
        add('source/'+name,Path(__file__).with_name(name))
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as z:
        for name,raw in sorted(data.items()):z.writestr(name,raw)
    with ZipFile(archive) as z:
        assert z.testzip() is None
        for name,raw in data.items():assert z.read(name)==raw
    save(a.output/'manifesto.json',dict(passed=True,functionalProcesses=470,negativeWireControls=2,errorContractProcesses=146,errorKindsPerProcess=2,
        measuredWindows=300,matchedTriples=100,profileProcesses=24,nativeUnitsRebuiltPerProvider=1,nativeUnitsReusedPerProvider=721,
        exports=205,productSourceChanged=False,providerPromoted=False,productionGrantsChanged=False,irq100kMeasured=False,
        fullNativeRebuildPerformed=False,fullAuditComplete=False,sdkBodiesPublished=False,pcTelemetryPublished=False,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(data),entrySha256={name:hashlib.sha256(raw).hexdigest() for name,raw in sorted(data.items())},
        ramEvidence=ram,sourceSha256=sha(source)))
    print(json.dumps(dict(passed=True,textEntries=len(data),archiveSha256=sha(archive))))


if __name__=='__main__':main()
