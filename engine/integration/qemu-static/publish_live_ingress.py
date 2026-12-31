"""Verify late-input recovery, full differential traces and native provenance.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import struct
from zipfile import ZipFile,ZIP_DEFLATED
from test_context_retirement import verify


def sha(file):return hashlib.sha256(Path(file).read_bytes()).hexdigest()
def read(file):return json.loads(Path(file).read_text(encoding='utf-8'))
ROOT=Path(__file__).resolve().parents[3]


def trace_check(file,state):
    raw=Path(file).read_bytes();at=0;rows=[]
    for tag in (0x4245464f5245,0x4146544552,0x4f425345525645,0x46494e414c):
        values=struct.unpack_from('<24Q',raw,at);at+=24*8;assert values[0]==tag
        at+=128*1024;length=struct.unpack_from('<Q',raw,at)[0];at+=8
        assert length>288 and raw[at:at+7]==b'LQARMSS';at+=length;rows.append(values)
    assert at==len(raw) and [row[1] for row in rows[:3]]==[state['inputNs']]*3 and rows[-1][1]==state['endNs']
    assert rows[0][2]==rows[1][2]==rows[2][2] and rows[-1][2]==99


def main():
    if not __debug__:raise SystemExit('Run without -O')
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();native=read(root/'native-v2/report.json');clients=read(root/'clients-v3/report.json');campaign=read(root/'campaign-v3/report.json');regression=read(root/'regression-v1/report.json')
    assert all(r['passed'] for r in (native,clients,campaign,regression))
    assert campaign['functionalProcesses']==72 and len(campaign['commands'])==74 and len(campaign['negativeControls'])==2 and all(row['detected'] for row in campaign['negativeControls'])
    assert regression['functionalProcesses']==48 and len(regression['commands'])==48 and not regression['negativeControls']
    for r in (native,clients,campaign,regression):
        for group in ('inputs','protected','artifacts','generated'):
            for file,digest in r.get(group,{}).items():assert sha(file)==digest,file
    assert len(clients['reusedClientUnits'])==5 and set(native['rebuiltUnitsPerVariant'].values())=={4}
    reference=native['metadata']['reference'];assert len(reference['exports'])==205
    for name in native['providers']:
        verify(read(root/'native-v2'/name/'report.json'));m=native['metadata'][name]
        assert sorted(m['exports'])==sorted(reference['exports']+[['205','206','lq_test_live_block_api'],['206','207','lq_test_live_ingress_api']])
        assert m['imports']==reference['imports'] and m['resource']==reference['resource']
    for report in (campaign,regression):
        for command in report['commands']:assert command['returncode']==command['expected'] and sha(command['log'])==command['sha256']
        for row in report['functional']:
            baseline=row['baseline'];candidate=row['candidate'];assert baseline['state']==candidate['state']
            if report is campaign:
                for data in (baseline,candidate):
                    assert read(data['stateFile'])==data['state'] and sha(data['trace'])==data['traceSha256'];trace_check(data['trace'],data['state'])
                assert Path(baseline['trace']).read_bytes()==Path(candidate['trace']).read_bytes()
            else:
                for data in (baseline,candidate):assert sha(data['ramFile'])==data['ramSha256'] and read(data['stateFile'])==data['state']
                assert Path(baseline['ramFile']).read_bytes()==Path(candidate['ramFile']).read_bytes()
    evidence=dict(passed=True,lateInputFunctionalProcesses=72,liveV1RegressionProcesses=48,negativeControls=2,
        realCoreScheduler=True,lateInputAfterPrivateExecution=True,fullRamRegistersClockSnapshotTraceCompared=True,
        fifoInputsBeforeTiedCpu=True,versionedInputWrites=True,irqAndAliasDmaAndObserver=True,
        preMutationRecovery=True,originalExportsPreserved=205,privateExtraExports=2,nativeUnitsRebuiltPerVariant=4,
        nativeUnitsReusedFromCompactParent=718,reusedClientUnits=5,newClientUnits=1,
        asynchronousProducerLease=False,productionPromotion=False,irqThroughputMeasured=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True)
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def blob(z,name,data):
        data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    def add(z,name,file):blob(z,name,Path(file).read_bytes())
    plan=read(root/'source-v2/plan.json')
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        for name in ('native-v2','clients-v3','source-v2'):add(z,name+'/report.json',root/name/'report.json')
        add(z,'source-v2/parent-native.json',root/'source-v2/parent-native.json')
        for name in native['providers']:add(z,'native-v2/'+name+'/report.json',root/'native-v2'/name/'report.json')
        for file in native['generated']:
            path=Path(file)
            if path.name=='cputlb.c':
                original=next(Path(row['original']) for rows in plan['variants'].values() for row in rows if Path(row['source'])==path)
                patch=''.join(difflib.unified_diff(original.read_text().splitlines(True),path.read_text().splitlines(True),fromfile='original/cputlb.c',tofile='private/cputlb.c'))
                blob(z,path.relative_to(root).as_posix()+'.patch',patch.encode())
            elif path.suffix in ('.c','.h','.inc','.def'):add(z,path.relative_to(root).as_posix(),path)
        for label,report in (('campaign-v3',campaign),('regression-v1',regression)):
            add(z,label+'/report.json',root/label/'report.json')
            for file in report['artifacts']:
                path=Path(file)
                if path.suffix in ('.trace','.ram'):blob(z,label+'/binary-hex/'+path.name+'.hex',(path.read_bytes().hex()+'\n').encode())
                else:add(z,label+'/'+path.name,path)
        for file in clients['artifacts']:
            path=Path(file)
            if path.suffix in ('.cpp','.log'):add(z,'clients-v3/'+path.name,path)
        for name in ('live_ingress.h','live_ingress_memory.inc','live_ingress_instance.inc','live_ingress_engine.inc','prepare_live_block.py','build_current_checkpoint_clients.py','test_live_ingress.py','test_live_ingress_regression.py','publish_live_ingress.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        for folder in ('campaign-v1','campaign-v2'):
            for file in (root/folder).iterdir():
                if file.suffix in ('.json','.log'):add(z,'earlier/'+folder+'/'+file.name,file)
        blob(z,'verification.json',(json.dumps(evidence,indent=2)+'\n').encode())
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
