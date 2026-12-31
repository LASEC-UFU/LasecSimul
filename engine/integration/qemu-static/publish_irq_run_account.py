"""Verify IRQ100k minimal accounting evidence, excluding binaries and SDKs.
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
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('experiment','output'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();root=a.experiment.resolve();folder=root/'campaign-v1';campaign=read(folder/'report.json')
    assert campaign['passed'] and campaign['measuredWindows']==28 and campaign['functionalWindows']==8 and not campaign['productionPromotion']
    for row in campaign['commands']:assert sha(row['log'])==row['sha256'] and row['returncode']==row['expected']
    assert len(campaign['negativeControls'])==1 and campaign['negativeControls'][0]['detected']
    assert 'checked CPU counter diverged' in (folder/'corrupt-counter.log').read_text()
    reports={};stats={}
    for name,item in campaign['accepted'].items():
        assert sha(item['report'])==item['sha256'];r=read(item['report']);reports[name]=r
        assert r['passed'] and r['registerSnapshotCompared'] and not r['productionPromotion']
        assert r['aggregateReceiptsComparedWithSeparateQueries']==(name=='verified')
        assert ('LQEMU_TEST_VERIFY_ACCOUNT' in r['environment'])==(name=='verified')
        for row in r['commands']:assert sha(row['log'])==row['sha256'] and not row['returncode']
        for row in r['functional']:
            backend=row['backend'];states=[];traces=[]
            for variant in ('baseline','candidate'):
                prefix='functional-'+backend+'-'+variant;file=folder/name/(prefix+'-state.json');state=read(file);states.append(state)
                assert sha(file)==row['reference' if variant=='baseline' else 'candidate']['stateSha256']
                assert state['ramBytes']==128*1024
                for phase in ('warmRamHex','endRamHex'):assert len(bytes.fromhex(state[phase]))==state['ramBytes']
                for phase in ('warmCpu','endCpu'):
                    assert len(state[phase]['regs'])==17 and set(state[phase]['clock'])=={'nowPs','periodNum','denominator','phase','frequencyHz'}
                body=(folder/name/(prefix+'.log')).read_text();assert 'irqReadOnlyPlan=' not in body and 'nativeFrontierProbe=' not in body
                traces.append([line for line in body.splitlines() if line.startswith('irqMmio=')])
            assert states[0]==states[1] and traces[0]==traces[1] and len(traces[0])==row['mmioLines'] and traces[0]
        rows=r['measurements'];assert len(rows)==(28 if name=='paired' else 0);computed={}
        for row in rows:
            data=json.loads(next(line.split('=',1)[1] for line in Path(row['log']).read_text().splitlines() if line.startswith('checkedIrqBench=')))
            assert all(row[key]==value for key,value in data.items()) and data['passed'] and data['interrupts']==10000
            assert data['measuredVirtualNs']==data['warmupNs']==100000000 and data['ownerCpu']==4 and data['affinityRestored'] and data['shutdownCompleted']
            assert not data['profileEnabled'] and not data['stateSnapshot']
        if rows:
            for backend in ('exclusive','service'):
                ratios=[];factors=[]
                for pair in range(7):
                    group={row['variant']:row for row in rows if row['backendName']==backend and row['pair']==pair};assert set(group)=={'baseline','candidate'}
                    ratios.append(group['candidate']['achievedFactor']/group['baseline']['achievedFactor']);factors.append(group['candidate']['achievedFactor'])
                computed[backend]=dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(factors))
        assert r['statistics']==computed;stats[name]=computed
    native=read(root/'native-v1/report.json');assert native['passed'] and native['rebuiltUnitsPerVariant']=={'fast':1,'corrupt':1}
    for group in ('generated','artifacts'):
        for file,digest in native[group].items():assert sha(file)==digest,file
    for name in native['providers']:
        verify(read(root/'native-v1'/name/'report.json'));assert len(native['metadata'][name]['exports'])==206
        assert sorted(native['metadata'][name]['exports'])==sorted(native['metadata']['reference']['exports']+[['205','206','lq_test_run_account']])
        assert native['metadata'][name]['imports']==native['metadata']['reference']['imports'] and native['metadata'][name]['resource']==native['metadata']['reference']['resource']
    for name in ('baseline-v1','candidate-v1'):
        r=read(root/name/'report.json');assert r['passed'] and r['minimalRunAccounting']==(name=='candidate-v1')
        for group in ('inputs','protected','artifacts'):
            for file,digest in r[group].items():assert sha(file)==digest,file
    a.output.mkdir(parents=True,exist_ok=False);archive=a.output/'evidencias.zip';entries={}
    def add(z,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr(name,data)
    evidence=dict(passed=True,statistics=stats,measuredWindows=28,functionalWindows=8,negativeControls=1,
        fullRamMmioCompared=True,registersCompared=17,clockFieldsCompared=5,originalExportsPreserved=205,privateExtraExports=1,
        nativeUnitsRebuiltPerVariant=1,nativeUnitsReusedPerVariant=721,readonlyPlannerEnabled=False,
        irqThroughputMeasured=True,productionPromotion=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True,sourceProvenance='exact generated private driver/component/session/benchmark and native engine; complete v10 parent and all reused inputs verified')
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as z:
        add(z,'campaign/report.json',folder/'report.json');add(z,'campaign/commands.json',folder/'commands.json')
        for file in folder.glob('*.log'):add(z,'campaign/'+file.name,file)
        for name in reports:
            for file in (folder/name).iterdir():
                if file.suffix in ('.json','.log'):add(z,name+'/'+file.name,file)
        for name in ('baseline-v1','candidate-v1','native-v1','source-v1'):
            add(z,name+'/report.json',root/name/'report.json')
            if (root/name/'commands.json').exists():add(z,name+'/commands.json',root/name/'commands.json')
            for file in (root/name).iterdir():
                if file.suffix in ('.cpp','.hpp','.inc'):add(z,name+'/'+file.name,file)
        for file in native['generated']:
            path=Path(file)
            if path.suffix in ('.c','.h','.inc','.def'):add(z,path.relative_to(root).as_posix(),path)
        for variant in native['providers']:add(z,'native-v1/'+variant+'/report.json',root/'native-v1'/variant/'report.json')
        add(z,'native-parent/report.json',native['nativeReport'])
        for name in ('run_account_receipt.h','run_account_receipt.inc','prepare_run_account.py','build_irq_run_account.py','test_irq_run_account.py','run_irq_account_campaign.py','publish_irq_run_account.py','build_private_native.py'):
            add(z,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(z,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        data=(json.dumps(evidence,indent=2)+'\n').encode();entries['verification.json']=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());z.writestr('verification.json',data)
    (a.output/'manifesto.json').write_bytes((json.dumps(dict(**evidence,archive=archive.name,archiveSha256=sha(archive),entries=entries),indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=sha(archive))))


if __name__=='__main__':main()
