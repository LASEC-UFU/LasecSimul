"""Verify and publish the private IRQ planner/aggregate-receipt experiments.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile,ZIP_DEFLATED

ROOT=Path(__file__).resolve().parents[3]


def digest(data):return hashlib.sha256(data).hexdigest()


def main():
    if not __debug__:raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--experiment',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();payload={};summaries={}
    def read(path):return json.loads(Path(path).read_text(encoding='utf-8'))
    def add(name,path):
        data=Path(path).read_bytes();data.decode('utf-8')
        assert b'\0' not in data and name not in payload,name
        payload[name]=data
    def verify_artifacts(report):
        for file,expected in report.get('artifacts',{}).items():assert digest(Path(file).read_bytes())==expected,file
    def commands(folder,report):
        for row in report['commands']:
            log=Path(row['log']);log=log if log.is_absolute() else folder/log
            expected=row.get('sha256',row.get('logSha256'));assert expected and digest(log.read_bytes())==expected,log
            # Compiler output stays private. Runtime logs are our own output.
            if any(flag in row['command'] for flag in ('-c','/showIncludes')) or row['name'].startswith(('link','deps','compile')):continue
            add(folder.name+'/logs/'+log.name,log)
        add(folder.name+'/commands.json',folder/'commands.json')
    for name in ('pilot-v1','pilot-v2','pilot-v3','pilot-receipt-v1','functional-receipt-v1'):
        folder=root/name;report=read(folder/'report.json');assert report['passed'] and not report['productionPromotion']
        assert not report['fullAuditComplete'] and not report['asynchronousInputsCertified']
        rows=report['measurements'];assert len(rows)==(0 if name=='functional-receipt-v1' else 28)
        if name=='functional-receipt-v1':
            assert report['aggregateReceiptsComparedWithSeparateQueries']
            assert report['environment']['LQEMU_TEST_VERIFY_RUN_RECEIPT']=='1'
        else:assert 'LQEMU_TEST_VERIFY_RUN_RECEIPT' not in report['environment']
        commands(folder,report)
        for functional in report['functional']:
            backend=functional['backend'];states=[];traces=[]
            for variant in ('baseline','candidate'):
                prefix='functional-'+backend+'-'+variant
                state=folder/(prefix+'-state.json');states.append(read(state))
                assert digest(state.read_bytes())==functional['reference' if variant=='baseline' else 'candidate']['stateSha256']
                add(name+'/'+state.name,state)
                lines=(folder/(prefix+'.log')).read_text(encoding='utf-8').splitlines()
                traces.append([line for line in lines if line.startswith('irqMmio=')])
            assert states[0]==states[1] and traces[0]==traces[1] and traces[0]
            assert len(traces[0])==functional['mmioLines']
            for key in ('warmRamHex','endRamHex'):assert len(bytes.fromhex(states[0][key]))==states[0]['ramBytes']
        for row in rows:
            data=Path(row['log']).read_bytes();assert digest(data)==row['sha256']
            result=json.loads(next(line.split('=',1)[1] for line in data.decode().splitlines() if line.startswith('checkedIrqBench=')))
            assert all(row[key]==value for key,value in result.items())
            assert result['passed'] and result['interrupts']==10000 and result['affinityRestored'] and result['shutdownCompleted']
            assert result['warmupNs']==result['measuredVirtualNs']==100000000 and not result['profileEnabled']
        for backend in ('exclusive','service'):
            if not rows:break
            ratios=[];candidate=[]
            for pair in range(7):
                group={row['variant']:row for row in rows if row['pair']==pair and row['backendName']==backend}
                assert set(group)=={'baseline','candidate'}
                ratios.append(group['candidate']['achievedFactor']/group['baseline']['achievedFactor'])
                candidate.append(group['candidate']['achievedFactor'])
            assert report['statistics'][backend]==dict(medianPairedRatio=statistics.median(ratios),candidateMedian=statistics.median(candidate))
        summaries[name]=report['statistics'];add(name+'/report.json',folder/'report.json')
        for file in folder.glob('*.json'):
            key=name+'/'+file.name
            if key not in payload:add(key,file)
    for name in ('build-v1','build-v2','build-v3','build-receipt-v2','native-receipt-v2','native-receipt-corrupt-v1'):
        folder=root/name;report=read(folder/'report.json');assert report['passed'] and not report['productionPromotion'];verify_artifacts(report)
        add(name+'/report.json',folder/'report.json')
        add(name+'/commands.json',folder/'commands.json')
        # Full own generated units/headers, no SDK or upstream source bodies.
        for directory in (folder,folder/'source'):
            if not directory.is_dir():continue
            for file in directory.iterdir():
                if file.suffix in ('.cpp','.c','.hpp','.h','.inc','.def'):
                    add(name+'/'+file.relative_to(folder).as_posix(),file)
        if (folder/'native-report.json').is_file():add(name+'/native-report.json',folder/'native-report.json')
        if (folder/'build-recipe.json').is_file():add(name+'/build-recipe.json',folder/'build-recipe.json')
    negative=root/'negative-receipt-v2';control=read(negative/'report.json');assert control['passed'];verify_artifacts(control)
    body=(negative/'corrupt-r7.log').read_text(encoding='utf-8')
    assert 'aggregate register sample differs from GDB' in body and control['commands'][-1]['returncode']==1
    commands(negative,control);add(negative.name+'/report.json',negative/'report.json');add(negative.name+'/negative.cpp',negative/'negative.cpp')
    surface=read(root/'surface-v1'/'report.json');assert surface['passed']
    original=surface['metadata']['base'];assert len(original['exports'])==205
    for name in ('receipt','mutant'):
        assert surface['metadata'][name]['exports']==dict(original['exports'],lq_test_irq_run_receipt=206)
        assert surface['metadata'][name]['imports']==original['imports']
    add('surface/report.json',root/'surface-v1'/'report.json')
    for file in Path(__file__).parent.iterdir():
        if file.name in ('build_irq_frontier_experiment.py','build_irq_receipt_experiment.py','build_irq_run_receipt.py',
                         'irq_readonly_plan.hpp','irq_run_receipt.h','irq_run_receipt_engine.inc','irq_run_receipt_instance.inc',
                         'test_irq_frontier_experiment.py','publish_irq_frontier_experiment.py','build_current_irq_benchmark.py',
                         'test_service_api.py','test_context_retirement.py','prepare_provider_resources.py'):
            add('tools-current/'+file.name,file)
    add('reference/irq_readonly_plan_test.cpp',ROOT/'engine/tests/irq_readonly_plan_test.cpp')
    add('reference/checked_irq.S',ROOT/'engine/benchmarks/firmware/stm32/checked_irq.S')
    for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):
        add('reference/'+name,ROOT/'core/src'/name)
    evidence=dict(passed=True,measuredWindows=112,statistics=summaries,aggregateReceiptCompared=True,
        corruptedReceiptRejected=True,originalExportsPreserved=205,privateExtraExports=1,
        productionPromotion=False,fullAuditComplete=False,target1xAchieved=False,target3xAchieved=False,
        asynchronousInputsCertified=False,completeRegisterSnapshotsAgainstBaselineCompared=False,
        sourceProvenance='exact generated units and artifact hashes; current tools are later revisions of some receipt inputs',
        coreGraphIncludesPendingSharedMemory=True)
    payload['verification.json']=(json.dumps(evidence,indent=2)+'\n').encode()
    args.output.mkdir(parents=True,exist_ok=False);archive=args.output/'evidencias.zip'
    with ZipFile(archive,'w',ZIP_DEFLATED,compresslevel=9) as bundle:
        for name,data in sorted(payload.items()):bundle.writestr(name,data)
    manifest=dict(**evidence,archive=archive.name,archiveSha256=digest(archive.read_bytes()),
        entries={name:dict(bytes=len(data),sha256=digest(data)) for name,data in sorted(payload.items())})
    (args.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
