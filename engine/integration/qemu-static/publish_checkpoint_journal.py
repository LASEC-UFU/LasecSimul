"""Verify and stream textual first-write journal evidence, excluding SDK bodies.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile,ZIP_DEFLATED
from native_checkpoint_update import apply
from run_checkpoint_cost import differences
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))


def source_delta(old,new):
    first,second=old.decode().splitlines(keepends=True),new.decode().splitlines(keepends=True)
    offsets=[0]
    for line in first:offsets.append(offsets[-1]+len(line))
    result=dict(normalizeNewlines=False,edits=[[offsets[i],offsets[j],''.join(second[k:l])] for tag,i,j,k,l in
        difflib.SequenceMatcher(None,first,second,autojunk=False).get_opcodes() if tag!='equal'])
    assert apply(old,result)==new
    return result


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();summaries={};reports={}
    for name,count in (('campaign-v1',330),('campaign-v2',348)):
        folder=root/name;report=read(folder/'report.json');reports[name]=report
        assert report['passed'] and report['functionalProcesses']==count and report['timedWindows']==168
        assert not report['productionPromotion'] and not report['irqThroughputMeasured'] and report['diagnosticFullRamOracle']
        for file,digest in report['artifacts'].items():assert sha(file)==digest,file
        for row in report['commands']:
            assert row['returncode']==row['expected'] and sha(row['log'])==row['sha256']
        assert len(report['negativeControls'])==4 and all(row['detected'] for row in report['negativeControls'])
        groups={}
        for row in report['functional']:
            if row['client'] in ('journal','code','prefix'):
                key=row['name'].rsplit('-',1)[0];groups.setdefault(key,[]).append(row)
            elif row['client']=='api':
                key='-'.join(row['name'].split('-')[:2]);groups.setdefault(key,[]).append(row)
            elif row['client']=='loop':
                record=row['record'];hz=row['name'].split('-')[1]
                baseline='loop-'+hz+'-baseline';expected=read(folder/(baseline+'.json'));ram=(folder/(baseline+'.ram')).read_bytes()
                assert not differences(expected,read(record['stateFile']),ram,Path(record['ramFile']).read_bytes())
        for key,rows in groups.items():
            assert len(rows)==(7 if key.startswith('api-') else 3),key
            assert all((row['state'],row['ramSha256'])==(rows[0]['state'],rows[0]['ramSha256']) for row in rows),key
            for row in rows:assert sha(folder/(row['name']+'.ram'))==row['ramSha256']
        expected=[]
        for mode in ('commit','prefix','replay','core'):
            for quantum in (16,64,256):
                rows=[row for row in report['pairs'] if row['mode']==mode and row['quantum']==quantum]
                assert len(rows)==7 and sorted(row['pair'] for row in rows)==list(range(7))
                for row in rows:
                    states={key:read(row[key]['stateFile']) for key in ('reference','fast')}
                    rams={key:Path(row[key]['ramFile']).read_bytes() for key in ('reference','fast')}
                    assert not differences(states['reference'],states['fast'],rams['reference'],rams['fast'])
                    assert row['ratio']==row['reference']['wallNs']/row['fast']['wallNs']
                    for key in states:
                        state=states[key];assert not state['profiled'] and state['affinityRestored'] and state['closed']
                        assert state['units']==8192 and state['warmup']==1024 and state['endCycles']-state['startCycles']==8192
                        assert row[key]['wallNs']==state['wallNs'] and row[key]['nsPerBlock']==state['wallNs']/state['blocks']
                expected.append(dict(mode=mode,quantum=quantum,pairs=7,medianRatio=statistics.median(row['ratio'] for row in rows),
                    medianCandidateNsPerBlock=statistics.median(row['fast']['nsPerBlock'] for row in rows)))
        assert report['summary']==expected;summaries[name]=expected
    for name in ('native-v2','native-v3'):
        report=read(root/name/'report.json');reports[name]=report;assert report['passed']
        for group in ('generated','artifacts'):
            for file,digest in report[group].items():assert sha(file)==digest,file
        assert len(report['metadata']['reference']['exports'])==205
        assert all(row==report['metadata']['reference'] for row in report['metadata'].values())
        assert set(report['rebuiltUnitsPerVariant'].values())=={3}
        for variant in report['providers']:verify(read(root/name/variant/'report.json'))
    clients=read(root/'clients-v3/report.json');assert clients['passed']
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    args.output.mkdir(parents=True,exist_ok=False);archive=args.output/'evidencias.zip';entries={}
    def blob(bundle,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());bundle.writestr(name,data)
    def add(bundle,name,file):blob(bundle,name,Path(file).read_bytes())
    evidence=dict(passed=True,statistics=summaries,functionalProcesses=[330,348],timedWindows=336,runtimeNegativeControls=4,
        originalExportsPreserved=205,rebuiltUnitsPerVariant=3,reusedNativeUnitsPerVariant=719,
        diagnosticFullRamOracle=True,dirtyBitmapClientsCleared=False,dirtyBitmapClientReserved=False,fullRamCopyInFastProvider=False,
        maximumBackupStorageStillReserved=True,productionPromotion=False,irqThroughputMeasured=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True,sourceProvenance='exact generated own sources; native TLB source archived only as verified delta over its hashed v10 input; current tools separately labelled')
    deltas={}
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as bundle:
        for name in ('campaign-v1','campaign-v2'):
            folder=root/name;report=reports[name];add(bundle,name+'/report.json',folder/'report.json')
            for file in sorted(report['artifacts']):
                path=Path(file)
                if path.suffix=='.ram':blob(bundle,name+'/ram/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
                elif path.suffix in ('.log','.json'):add(bundle,name+'/'+path.name,path)
        for name in ('native-v2','native-v3'):
            folder=root/name;report=reports[name];add(bundle,name+'/report.json',folder/'report.json')
            base=read(report['nativeReport']);verify(base);add(bundle,name+'/base-native-report.json',report['nativeReport'])
            old=next(Path(file) for file in base['sourceHashes'] if Path(file).name=='cputlb.c').read_bytes()
            for variant in report['providers']:add(bundle,name+'/'+variant+'/report.json',folder/variant/'report.json')
            for file in sorted(report['generated']):
                path=Path(file)
                if path.suffix not in ('.c','.h','.inc'):continue
                relative=path.relative_to(root)
                if path.name=='cputlb.c':
                    new=path.read_bytes();key=(hashlib.sha256(old).hexdigest(),sha(path))
                    if key not in deltas:deltas[key]=source_delta(old,new)
                    delta=deltas[key]
                    assert apply(old,delta)==new
                    blob(bundle,relative.as_posix()+'.delta.json',(json.dumps(dict(beforeSha256=hashlib.sha256(old).hexdigest(),afterSha256=sha(path),delta=delta),indent=2)+'\n').encode())
                else:add(bundle,relative.as_posix(),path)
        for name in ('clients-v3','source-v2','source-v3','smoke-v1','smoke-v2'):
            add(bundle,name+'/report.json',root/name/'report.json')
        for name in ('clients-v2','clients-v3'):
            add(bundle,name+'/journal.cpp',root/name/'journal.cpp')
        for path in sorted((root/'profile-v1').iterdir()):
            if path.suffix in ('.json','.log'):add(bundle,'profile-diagnostic-only/'+path.name,path)
        for name in ('checkpoint_journal.h','checkpoint_journal_memory.inc','checkpoint_journal_tlb.inc','prepare_checkpoint_journal.py',
                     'test_checkpoint_journal.py','publish_checkpoint_journal.py','build_current_checkpoint_clients.py','build_private_native.py'):
            add(bundle,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('core_checked_checkpoint_journal.cpp','core_checked_checkpoint_api.cpp','core_checked_checkpoint_prefix.cpp','core_checked_checkpoint_code.cpp','core_checked_checkpoint_cost.cpp'):
            add(bundle,'clients/'+name,ROOT/'engine/tests'/name)
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(bundle,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        blob(bundle,'verification.json',(json.dumps(evidence,indent=2)+'\n').encode())
    manifest=dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries)
    (args.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
