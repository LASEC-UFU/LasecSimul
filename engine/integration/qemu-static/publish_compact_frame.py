"""Verify and stream native compact-frame evidence, excluding SDK/binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import struct
from zipfile import ZipFile,ZIP_DEFLATED
from run_checkpoint_cost import differences
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]
def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();folder=root/'campaign-v1';report=read(folder/'report.json')
    assert report['passed'] and report['functionalProcesses']==384 and report['timedWindows']==168
    assert report['diagnosticNumericCpuControllerOracle'] and not report['diagnosticFullRamOracle'] and not report['productionPromotion']
    for group in ('inputs','artifacts'):
        for file,digest in report[group].items():assert sha(file)==digest,file
    assert len(report['negativeControls'])==7 and all(row['detected'] for row in report['negativeControls'])
    for row in report['commands']:assert row['returncode']==row['expected'] and sha(row['log'])==row['sha256']
    groups={};frameCases=0
    for row in report['functional']:
        if row['client'] in ('frame','journal','prefix','code'):
            key=row['name'].rsplit('-',1)[0];groups.setdefault(key,[]).append(row)
            path=folder/(row['name']+'.ram');assert sha(path)==row['ramSha256']
            if row['client']=='frame':
                raw=path.read_bytes();at=128*1024
                for tag,version in ((1,1),(2,22),(3,4),(4,3),(5,1)):
                    actual,schema,length,reserved=struct.unpack_from('>4I',raw,at)
                    assert (actual,schema,reserved)==(tag,version,0) and length and at+16+length<=len(raw)
                    at+=16+length
                assert at==len(raw);frameCases+=1
        elif row['client']=='api':groups.setdefault('-'.join(row['name'].split('-')[:2]),[]).append(row)
        elif row['client']=='loop':
            hz=row['name'].split('-')[1];expected=read(folder/('loop-'+hz+'-baseline.json'));ram=(folder/('loop-'+hz+'-baseline.ram')).read_bytes();record=row['record']
            assert not differences(expected,read(record['stateFile']),ram,Path(record['ramFile']).read_bytes())
    assert frameCases==36
    for key,rows in groups.items():
        assert len(rows)==(7 if key.startswith('api-') else 3),key
        assert all((row['state'],row['ramSha256'])==(rows[0]['state'],rows[0]['ramSha256']) for row in rows),key
    summary=[]
    for mode in ('commit','prefix','replay','core'):
        for quantum in (16,64,256):
            rows=[row for row in report['pairs'] if row['mode']==mode and row['quantum']==quantum]
            assert len(rows)==7 and sorted(row['pair'] for row in rows)==list(range(7))
            for row in rows:
                states={name:read(row[name]['stateFile']) for name in ('reference','fast')};rams={name:Path(row[name]['ramFile']).read_bytes() for name in states}
                assert not differences(states['reference'],states['fast'],rams['reference'],rams['fast'])
                for name,state in states.items():
                    assert not state['profiled'] and state['affinityRestored'] and state['closed'] and not state['mmioCalls']
                    assert state['units']==8192 and state['warmup']==1024 and state['endCycles']-state['startCycles']==8192
                    assert row[name]['wallNs']==state['wallNs'] and row[name]['nsPerBlock']==state['wallNs']/state['blocks']
                assert row['ratio']==row['reference']['wallNs']/row['fast']['wallNs']
            summary.append(dict(mode=mode,quantum=quantum,pairs=7,medianRatio=statistics.median(row['ratio'] for row in rows),
                medianCandidateNsPerBlock=statistics.median(row['fast']['nsPerBlock'] for row in rows)))
    assert summary==report['summary']
    native=read(root/'native-v4/report.json');assert native['passed'] and set(native['rebuiltUnitsPerVariant'].values())=={2}
    assert len(native['metadata']['reference']['exports'])==205 and all(row==native['metadata']['reference'] for row in native['metadata'].values())
    for group in ('generated','artifacts'):
        for file,digest in native[group].items():assert sha(file)==digest,file
    for variant in native['providers']:verify(read(root/'native-v4'/variant/'report.json'))
    verify(read(root/'source-v4/parent-native.json'))
    clients=read(root/'clients-v3/report.json');assert clients['passed'] and len(clients['binaries'])==6 and len(clients['reusedClientUnits'])==5
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    payload=read(root/'payload-v4/report.json');assert payload['passed'] and payload['bytes']==104
    for group in ('inputs','artifacts'):
        for file,digest in payload[group].items():assert sha(file)==digest,file
    args.output.mkdir(parents=True,exist_ok=False);archive=args.output/'evidencias.zip';entries={}
    def blob(bundle,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());bundle.writestr(name,data)
    def add(bundle,name,file):blob(bundle,name,Path(file).read_bytes())
    evidence=dict(passed=True,functionalProcesses=384,timedWindows=168,negativeControls=7,summary=summary,
        publicSnapshotFrameCases=36,frameAbortRepeatsPerCandidate=32,nativeOpaqueSyntheticStates=32,
        diagnosticNumericCpuControllerOracle=True,completeMappedRamCompared=True,
        originalExportsPreserved=205,nativeFrameUnitsRebuiltPerVariant=2,nativeUnitsReusedFromJournalParent=720,
        journalParentBaseUnitsChanged=3,uniqueChangedUnitsAgainstFullV10=4,
        fastPortableWireCpuPlanRemoved=True,framePoolBytes=13376,framePoolLifetime='native owner thread TLS; not a process restart proof',
        productionPromotion=False,irqThroughputMeasured=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True,fullSdkSourcesIncluded=False,distributionApproved=False,
        sourceProvenance='exact generated native owner wrappers/helpers and current test sources; immutable complete v10 and journal parent receipts checked')
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as bundle:
        add(bundle,'campaign/report.json',folder/'report.json')
        for file in sorted(report['artifacts']):
            path=Path(file)
            if path.suffix=='.ram':blob(bundle,'campaign/ram/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
            elif path.suffix in ('.json','.log'):add(bundle,'campaign/'+path.name,path)
        for name in ('native-v4','clients-v3','source-v4','payload-v4','smoke-v4'):add(bundle,name+'/report.json',root/name/'report.json')
        add(bundle,'source-v4/parent-native.json',root/'source-v4/parent-native.json')
        for variant in native['providers']:add(bundle,'native-v4/'+variant+'/report.json',root/'native-v4'/variant/'report.json')
        for file in sorted(native['generated']):
            path=Path(file)
            if path.suffix in ('.h','.inc','.c'):add(bundle,path.relative_to(root).as_posix(),path)
        for name in ('compact_frame.h','compact_frame_capture.inc','compact_frame_irq.inc','compact_frame_synthetic.inc','prepare_compact_frame.py',
                     'prepare_compact_frame_payload.py','test_compact_frame.py','publish_compact_frame.py','build_current_checkpoint_clients.py','test_checkpoint_journal.py','run_checkpoint_cost.py'):
            add(bundle,'tools-current/'+name,Path(__file__).with_name(name))
        add(bundle,'client/frame.cpp',root/'clients-v3/frame.cpp')
        for name in ('compact_frame_payload.S','compact_frame_payload.hpp'):add(bundle,'fixture/'+name,ROOT/'engine/tests/fixtures'/name)
        for name in ('symbols.log','relocations.log'):add(bundle,'payload/'+name,root/'payload-v4'/name)
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(bundle,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        blob(bundle,'verification.json',(json.dumps(evidence,indent=2)+'\n').encode())
    manifest=dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries)
    (args.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
