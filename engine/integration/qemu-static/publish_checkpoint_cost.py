"""Freeze cost evidence and native capture samples as own text only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from native_packet_sdk import sha,save
from run_checkpoint_cost import STATE_FIELDS,differences
from test_service_api import ROOT


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build','cost','profile','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();paths={name:getattr(a,name) for name in ('build','cost','profile')}
    reports={name:json.loads(file.read_text()) for name,file in paths.items()}
    build,cost,profile=(reports[name] for name in ('build','cost','profile'))
    assert all(report['passed'] for report in reports.values())
    assert cost['pairedWindows']==560 and cost['functionalProcesses']==66 and cost['negativeControls']==8
    assert len(cost['records'])==653 and cost['phaseProcesses']==12
    assert profile['processes']==12 and profile['samples']==204 and profile['nativeUnitsRebuilt']==1
    for report in reports.values():
        for group in ('inputs','protected','artifacts','closures','reusedObjects','generated'):
            for file,digest in report.get(group,{}).items():assert sha(file)==digest,file
    expected={key:json.loads(Path(row['file']).read_text()) for key,row in cost['references'].items()}
    for row in cost['records']:
        reference=expected[str(row['hz'])+'-'+str(row['units'])]
        actual=json.loads(Path(row['state']).read_text());raw=Path(row['ram']).read_bytes()
        diff=differences(reference['state'],actual,bytes.fromhex(reference['ramSnapshotsHex']),raw)
        if row['control'] in ('none','profile'):assert not diff,(row['label'],diff)
        else:
            required={'ram':'fullRam','xpsr':'regs','clock':'clock','missing':'units'}[row['control']]
            assert required in diff,(row['label'],diff)
    native_reference=expected['168000000-16384']
    for row in profile['records']:
        actual=json.loads(Path(row['state']).read_text());raw=Path(row['ram']).read_bytes()
        assert not differences(native_reference['state'],actual,bytes.fromhex(native_reference['ramSnapshotsHex']),raw)
    payload={}
    def add(name,file,digest=None):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in payload
        if digest:assert hashlib.sha256(data).hexdigest()==digest,file
        payload[name]=data
    for name,file in paths.items():add('reports/'+name+'.json',file)
    for row in cost['commands']:
        file=Path(row['log']);add('cost/logs/'+file.name,file,cost['artifacts'][str(file)])
    for row in cost['records']:
        file=Path(row['state']);add('cost/windows/'+file.name,file,cost['artifacts'][str(file)])
    for key,row in cost['references'].items():add('cost/reference/'+key+'.json',row['file'],row['sha256'])
    for row in cost['oracleControls']:
        record=row['record'];raw=Path(record['ram']).read_bytes();assert sha(record['ram'])==cost['artifacts'][record['ram']]
        payload['cost/controls/'+record['label']+'.ram.json']=(json.dumps(dict(ramSnapshotsHex=raw.hex(),sha256=sha(record['ram'])))+'\n').encode()
    for row in profile['commands']:
        if row['name'] in ('dependencies','compile','link'):continue
        file=Path(row['log']);add('native-profile/logs/'+file.name,file,profile['artifacts'][str(file)])
    for row in profile['records']:
        file=Path(row['state']);add('native-profile/windows/'+file.name,file,profile['artifacts'][str(file)])
    for file in (a.build.parent/'source').rglob('*'):
        if file.is_file():
            relative=file.relative_to(a.build.parent/'source');canonical=str((ROOT/relative).resolve())
            digest=build['inputs'].get(canonical,build['closures'].get(canonical));assert digest,canonical
            add('source/'+relative.as_posix(),file,digest)
    for name in ('run_checkpoint_cost.py','profile_checkpoint_capture.py'):
        file=Path(__file__).with_name(name).resolve()
        digest=cost['inputs'].get(str(file),profile['inputs'].get(str(file)));assert digest,file
        add('source/engine/integration/qemu-static/'+name,file,digest)
    add('source/engine/integration/qemu-static/'+Path(__file__).name,__file__)
    for name in ('checkpoint-phases.h','arm_instance.c','arm_checkpoint.inc','closure.json'):
        file=(a.profile.parent/name).resolve();add('native-profile/source/'+name,file,profile['generated'][str(file)])
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencia-texto.zip'
    with ZipFile(archive,'x',ZIP_DEFLATED) as output:
        for name,data in sorted(payload.items()):output.writestr(name,data)
    with ZipFile(archive) as check:
        assert not check.testzip()
        for name,data in payload.items():assert check.read(name)==data
    save(a.output/'manifesto.json',dict(passed=True,processes=653,nativeProfileProcesses=12,functionalProcesses=66,negativeControls=8,
        pairedWindows=560,pairedComparisons=280,publicCallPhaseProcesses=12,nativePhaseSamples=204,
        ramBytes=131072,ramSnapshotsPerWindow=2,registers=17,clockFields=5,fullStateRecheckedOnPublication=True,
        syntheticRamLoop=True,originalFirmwareUsed=False,irq100kMeasured=False,productionGrantsChanged=False,
        nativeProviderPromoted=False,nativeProfileUnitsRebuilt=1,nativeProfileUnitsReused=721,
        archive=archive.name,archiveSha256=sha(archive),textEntries=len(payload),
        entrySha256={name:hashlib.sha256(data).hexdigest() for name,data in sorted(payload.items())},
        sdkBodiesPublished=False,pcTelemetryPublished=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,textEntries=len(payload),archiveSha256=sha(archive))))

if __name__=='__main__':main()
