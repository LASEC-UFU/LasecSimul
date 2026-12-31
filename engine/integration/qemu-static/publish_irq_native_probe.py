"""Verify and stream real-TCG IRQ forecast evidence, with no binary payloads.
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
    args=parser.parse_args();root=args.experiment.resolve();campaign=root/'campaign-v1';accepted=read(campaign/'report.json')
    assert accepted['passed'] and accepted['measuredWindows']==56 and not accepted['productionPromotion'] and not accepted['futureAcceptanceEnabled']
    for file,digest in accepted['inputs'].items():assert sha(file)==digest,file
    for row in accepted['commands']:
        assert row['returncode']==row['expected'] and sha(row['log'])==row['sha256']
    assert len(accepted['negativeControls'])==2
    for row in accepted['negativeControls']:
        assert row['detected'] and sha(row['log'])==row['sha256'] and row['marker'] in Path(row['log']).read_text(encoding='utf-8')
    reports={};stats={};verifiedProbes={}
    for name,item in accepted['accepted'].items():
        assert sha(item['report'])==item['sha256'];report=read(item['report']);reports[name]=report
        assert report['passed'] and report['registerSnapshotCompared'] and not report['asynchronousInputsCertified']
        diagnostic=name.startswith('verified-');assert report['nativeProbesRestoredAndVerified']==diagnostic
        assert ('LQEMU_TEST_VERIFY_NATIVE_FRONTIER' in report['environment'])==diagnostic
        for row in report['commands']:
            assert row['returncode']==0 and sha(row['log'])==row['sha256']
        for row in report['functional']:
            backend=row['backend'];states=[];traces=[]
            for variant in ('baseline','candidate'):
                prefix='functional-'+backend+'-'+variant;file=campaign/name/(prefix+'-state.json');state=read(file);states.append(state)
                assert sha(file)==row['reference' if variant=='baseline' else 'candidate']['stateSha256']
                assert state['ramBytes']==128*1024
                for phase in ('warmRamHex','endRamHex'):assert len(bytes.fromhex(state[phase]))==state['ramBytes']
                for phase in ('warmCpu','endCpu'):
                    assert len(state[phase]['regs'])==17 and set(state[phase]['clock'])=={'nowPs','periodNum','denominator','phase','frequencyHz'}
                    assert state[phase]['clock']['frequencyHz']==16000000
                body=(campaign/name/(prefix+'.log')).read_text(encoding='utf-8');traces.append([line for line in body.splitlines() if line.startswith('irqMmio=')])
                if variant=='candidate' and backend=='exclusive':
                    probe=row['candidate']['nativeProbe'];assert probe['opened']==probe['restored'] and probe['opened']>0
                    assert probe['verified']==(probe['calls'] if diagnostic else 0)
                    if diagnostic:verifiedProbes[name]=probe
            assert states[0]==states[1] and traces[0] and traces[0]==traces[1] and len(traces[0])==row['mmioLines']
        rows=report['measurements'];assert len(rows)==(0 if diagnostic else 28)
        for row in rows:
            body=Path(row['log']).read_text(encoding='utf-8');data=json.loads(next(line.split('=',1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
            assert all(row[key]==value for key,value in data.items())
            assert data['passed'] and data['interrupts']==10000 and data['warmupNs']==data['measuredVirtualNs']==100000000
            assert not data['profileEnabled'] and not data['stateSnapshot'] and data['affinityRestored'] and data['shutdownCompleted'] and data['ownerCpu']==4
        computed={}
        if rows:
            for backend in ('exclusive','service'):
                ratios=[];factors=[]
                for pair in range(7):
                    group={row['variant']:row for row in rows if row['backendName']==backend and row['pair']==pair}
                    assert set(group)=={'baseline','candidate'}
                    ratios.append(group['candidate']['achievedFactor']/group['baseline']['achievedFactor']);factors.append(group['candidate']['achievedFactor'])
                computed[backend]=dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(factors))
        assert report['statistics']==computed;stats[name]=computed
    builds={}
    for name in ('baseline-v2','probe-v3','probe-corrupt-v2'):
        folder=root/name;report=read(folder/'report.json');builds[name]=report
        assert report['passed'] and report['nativeProbeCpuSnapshots'] and not report['productionPromotion']
        for group in ('inputs','protected','artifacts'):
            for file,digest in report[group].items():assert sha(file)==digest,file
    for file in accepted['inputs']:
        if file.endswith('report.json'):
            report=read(file)
            if 'providerSha256' in report:verify(report)
            elif 'providers' in report and 'fast' in report['providers']:
                verify(read(Path(file).parent/'fast/report.json'))
    args.output.mkdir(parents=True,exist_ok=False);archive=args.output/'evidencias.zip';entries={}
    def add(bundle,name,file):
        data=Path(file).read_bytes();data.decode('utf-8');assert b'\0' not in data and name not in entries,name
        entries[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());bundle.writestr(name,data)
    result=dict(passed=True,statistics=stats,diagnosticProbes=verifiedProbes,measuredWindows=56,functionalWindows=16,
        negativeControls=2,fullRamMmioCompared=True,registersCompared=17,clockFieldsCompared=5,
        nativeStateRestoredAfterEachVerifiedProbe=True,productionPromotion=False,fullAuditComplete=False,
        target3xAchieved=False,asynchronousInputsCertified=False,futureAcceptanceEnabled=False,
        coreGraphIncludesPendingSharedMemory=True,nativeObjectRebuildThisStage=False,
        sourceProvenance='exact generated private benchmark/component/driver/header sources and receipts; providers verified against their complete v10 or derived journal graph')
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as bundle:
        add(bundle,'campaign/report.json',campaign/'report.json');add(bundle,'campaign/commands.json',campaign/'commands.json')
        for file in campaign.glob('*.log'):add(bundle,'campaign/'+file.name,file)
        for name in reports:
            for file in sorted((campaign/name).iterdir()):
                if file.suffix in ('.json','.log'):add(bundle,name+'/'+file.name,file)
        for name,report in builds.items():
            folder=root/name;add(bundle,name+'/report.json',folder/'report.json');add(bundle,name+'/commands.json',folder/'commands.json')
            for file in folder.iterdir():
                if file.suffix in ('.cpp','.hpp','.inc'):add(bundle,name+'/'+file.name,file)
        for file in accepted['inputs']:
            if file.endswith('report.json') and file not in (str(root/name/'report.json') for name in builds):
                add(bundle,'provider-and-fixture/'+Path(file).parent.name+'-report.json',file)
        for name in ('native_frontier_probe.hpp','irq_native_probe_state.inc','build_irq_native_probe_experiment.py','test_irq_native_probe_experiment.py',
                     'test_irq_native_probe_campaign.py','publish_irq_native_probe.py','build_irq_frontier_experiment.py','test_irq_frontier_experiment.py','build_current_irq_benchmark.py'):
            add(bundle,'tools-current/'+name,Path(__file__).with_name(name))
        for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):add(bundle,'pending-core-inputs/'+name,ROOT/'core/src'/name)
        data=(json.dumps(result,indent=2)+'\n').encode();entries['verification.json']=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());bundle.writestr('verification.json',data)
    manifest=dict(**result,archive=archive.name,archiveSha256=sha(archive),entries=entries)
    (args.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(entries),archiveSha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
