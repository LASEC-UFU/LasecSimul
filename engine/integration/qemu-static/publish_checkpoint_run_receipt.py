"""Verify and publish aggregate checkpoint evidence, without SDK/binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify

ROOT=Path(__file__).resolve().parents[3]
def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):parser.add_argument('--'+name,type=Path,required=True)
    a=parser.parse_args();root=a.experiment.resolve();folder=root/'campaign-v1';r=read(folder/'report.json')
    assert r['passed'] and r['functionalProcesses']==30 and r['measuredWindows']==42 and r['postBeginFailuresReturnLiveToken']
    for group in ('inputs','artifacts'):
        for file,digest in r[group].items():assert sha(file)==digest,file
    for row in r['commands']:assert row['returncode']==row['expected'] and sha(row['log'])==row['sha256']
    def equal(left,right):
        assert {k:v for k,v in left['state'].items() if k!='wallNs'}=={k:v for k,v in right['state'].items() if k!='wallNs'}
        for row in (left,right):assert read(row['stateFile'])==row['state'] and sha(row['ramFile'])==row['ramSha256']
        assert Path(left['ramFile']).read_bytes()==Path(right['ramFile']).read_bytes()
    for row in r['functional']:
        if 'separate' in row:equal(row['separate'],row['aggregate'])
        else:
            actual=row['aggregate'];assert read(actual['stateFile'])==actual['state'] and sha(actual['ramFile'])==actual['ramSha256']
            assert actual['state']['cycles']==0
    summary=[]
    for mode in ('commit','abort','prefix'):
        rows=[row for row in r['pairs'] if row['mode']==mode];assert len(rows)==7 and sorted(row['pair'] for row in rows)==list(range(7))
        for row in rows:
            equal(row['separate'],row['aggregate']);assert row['ratio']==row['separate']['state']['wallNs']/row['aggregate']['state']['wallNs']
            assert row['aggregate']['state']['blocks']==row['separate']['state']['blocks']==2048
        summary.append(dict(mode=mode,pairs=7,medianRatio=statistics.median(row['ratio'] for row in rows),medianAggregateNsPerBlock=statistics.median(row['aggregate']['state']['wallNs']/2048 for row in rows)))
    assert r['summary']==summary and len(r['negativeControls'])==1 and r['negativeControls'][0]['detected']
    parent=r['metadata']['parent'];assert len(parent['exports'])==205
    for key,row in r['metadata'].items():
        if key=='parent':continue
        assert sorted(row['exports'])==sorted(parent['exports']+[['205','206','lq_test_checkpoint_run']])
        assert row['imports']==parent['imports'] and row['resource']==parent['resource']
    builds={}
    for name in ('native-v2','native-corrupt-v2','native-run-failure-v1','native-sample-failure-v1'):
        report=read(root/name/'report.json');assert report['passed'];verify(read(report['nativeReport']));builds[name]=report
        for group in ('inputs','artifacts','closures'):
            for file,digest in report[group].items():assert sha(file)==digest,file
    clients=read(root/'clients-v3/report.json');assert len(clients['reusedClientUnits'])==4
    for group in ('inputs','protected','artifacts'):
        for file,digest in clients[group].items():assert sha(file)==digest,file
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    result=dict(passed=True,functionalProcesses=30,measuredWindows=42,negativeControls=1,injectedPostBeginFailureModes=2,summary=summary,
        originalExportsPreserved=205,privateExtraExports=1,postBeginFailuresReturnLiveToken=True,fullRamRegistersClockCompared=True,
        coreSchedulerIntegration=False,productionPromotion=False,irqThroughputMeasured=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True,sourceProvenance='exact generated private instance/engine sources and receipts; current builder tools separately labelled')
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'campaign/report.json',folder/'report.json')
        for file in r['artifacts']:
            path=Path(file)
            if path.suffix=='.ram':blob(z,'campaign/ram/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
            elif path.suffix in ('.json','.log'):add(z,'campaign/'+path.name,path)
        for name,report in builds.items():
            add(z,name+'/report.json',root/name/'report.json');add(z,name+'/native-report.json',report['nativeReport'])
            add(z,name+'/parent-native.json',root/(name+'-parent.json'))
            add(z,name+'/build-recipe.json',root/name/'build-recipe.json')
            for file in (root/name/'source').iterdir():
                if file.suffix in ('.c','.h','.inc','.def'):add(z,name+'/source/'+file.name,file)
        add(z,'clients/report.json',root/'clients-v3/report.json');add(z,'clients/aggregate.cpp',root/'clients-v3/aggregate.cpp')
        for name in ('checkpoint_run_receipt.h','checkpoint_run_instance.inc','checkpoint_run_engine.inc','build_checkpoint_run_receipt.py',
                     'test_checkpoint_run_receipt.py','publish_checkpoint_run_receipt.py','build_irq_run_receipt.py','build_current_checkpoint_clients.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        blob(z,'verification.json',(json.dumps(result,indent=2)+'\n').encode())
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**result,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
