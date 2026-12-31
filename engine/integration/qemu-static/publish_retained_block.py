"""Publish verified retained native result evidence; no binaries or SDK.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]
def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();folder=root/'campaign-v6';r=read(folder/'report.json')
    assert r['passed'] and r['functionalProcesses']==51 and r['publicNativeSnapshotsCompared'] and r['rawWorkUnchangedByForwardApply'] and not r['coreSchedulerIntegration']
    for group in ('inputs','artifacts'):
        for file,digest in r[group].items():assert sha(file)==digest,file
    assert len(r['commands'])==54 and len(r['negativeControls'])==3 and all(row['detected'] for row in r['negativeControls'])
    for row in r['commands']:assert sha(row['log'])==row['sha256'] and row['returncode']==row['expected']
    for row in r['functional']:
        for name in ('baseline','candidate'):
            if name not in row:continue
            data=row[name];assert read(data['stateFile'])==data['state'] and sha(data['ramFile'])==data['ramSha256']
            assert len(data['state']['regs'])==17
            raw=Path(data['ramFile']).read_bytes();assert len(raw)==128*1024+data['state']['snapshotBytes'] and raw[128*1024:128*1024+7]==b'LQARMSS'
        if 'baseline' in row:
            assert row['baseline']['state']==row['candidate']['state']
            assert Path(row['baseline']['ramFile']).read_bytes()==Path(row['candidate']['ramFile']).read_bytes()
        else:assert row['originChangeRefused']
    native=read(root/'native-v5/report.json');assert native['passed'] and set(native['rebuiltUnitsPerVariant'].values())=={3}
    for group in ('generated','artifacts'):
        for file,digest in native[group].items():assert sha(file)==digest,file
    parent=native['metadata']['reference'];assert len(parent['exports'])==205
    for name in native['providers']:
        verify(read(root/'native-v5'/name/'report.json'));metadata=native['metadata'][name]
        assert sorted(metadata['exports'])==sorted(parent['exports']+[['205','206','lq_test_retained_block']])
        assert metadata['imports']==parent['imports'] and metadata['resource']==parent['resource']
    clients=read(root/'clients-v5/report.json');assert len(clients['reusedClientUnits'])==4
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    verify(read(root/'source-v5/parent-native.json'))
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    evidence=dict(passed=True,functionalProcesses=51,negativeControls=3,rawWorkUnchangedByForwardApply=True,publicNativeSnapshotsCompared=True,
        acceptedOriginVisibleAfterSeal=True,fullRamRegistersClockCompared=True,originalExportsPreserved=205,privateExtraExports=1,
        nativeUnitsRebuiltPerVariant=3,nativeUnitsReusedFromCompactParent=719,fullMappedBackingCopies=True,
        exhaustiveOriginBytesChecked=True,selectiveForwardWrites=True,codeInvalidationByBacking=True,globalTBFlush=False,reusableBuffersAndFrame=True,releaseFreesPool=True,coreSchedulerIntegration=False,productionPromotion=False,irqThroughputMeasured=False,
        target3xAchieved=False,fullAuditComplete=False,coreGraphIncludesPendingSharedMemory=True,
        sourceProvenance='exact generated own native wrappers/helpers, complete verified parent closure and linked Main client; no external bodies')
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'campaign/report.json',folder/'report.json')
        for file in r['artifacts']:
            path=Path(file)
            if path.suffix=='.ram':blob(z,'campaign/ram/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
            elif path.suffix in ('.json','.log'):add(z,'campaign/'+path.name,path)
        for name in ('source-v5','native-v5','clients-v5'):add(z,name+'/report.json',root/name/'report.json')
        add(z,'source-v5/parent-native.json',root/'source-v5/parent-native.json')
        for file in native['generated']:
            path=Path(file)
            if path.suffix in ('.c','.h','.inc','.def'):add(z,path.relative_to(root).as_posix(),path)
        for name in native['providers']:add(z,'native-v5/'+name+'/report.json',root/'native-v5'/name/'report.json')
        for name in ('retained_block.h','retained_memory.h','retained_memory.inc','retained_block_engine.inc','retained_block_instance.inc','prepare_retained_block.py','test_retained_block.py','publish_retained_block.py','build_current_checkpoint_clients.py','build_private_native.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        add(z,'client/retained.cpp',root/'clients-v5/retained.cpp')
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        blob(z,'verification.json',(json.dumps(evidence,indent=2)+'\n').encode())
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
