"""Verify and publish textual evidence of the rejected IRQ quantum candidates.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZipFile, ZIP_DEFLATED

ROOT=Path(__file__).resolve().parents[3]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    if not __debug__:
        raise SystemExit('Run without -O')
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--experiment',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();root=args.experiment.resolve();payload={}

    def add(name,file):
        data=Path(file).read_bytes();data.decode('utf-8')
        assert b'\0' not in data and name not in payload,name
        payload[name]=data

    def read(file):
        return json.loads(Path(file).read_text(encoding='utf-8'))

    measured=root/'pilot-v2';rows=read(measured/'measurements.json')
    summary=read(measured/'summary.json')
    assert len(rows)==28 and summary['passed'] and summary['windows']==28
    assert len({(r['pair'],r['backendName'],r['variant']) for r in rows})==28
    for row in rows:
        log=Path(row['log']);data=log.read_bytes();assert sha(data)==row['sha256']
        result=json.loads(next(line.split('=',1)[1] for line in data.decode().splitlines() if line.startswith('checkedIrqBench=')))
        assert all(row[key]==value for key,value in result.items())
        assert result['passed'] and result['affinityRestored'] and result['shutdownCompleted']
        assert not result['profileEnabled'] and not result['stateSnapshot']
        assert result['interrupts']==10000 and result['clockHz']==16000000 and result['irqHz']==100000
        assert result['measuredVirtualNs']==result['warmupNs']==100000000 and result['requestedFactor']==0
        add('measured/'+log.name,log)
    for backend in ('exclusive','service'):
        pairs=[];candidate=[]
        for pair in range(7):
            group={r['variant']:r for r in rows if r['pair']==pair and r['backendName']==backend}
            assert set(group)=={'baseline','cap16-v2'}
            pairs.append(group['cap16-v2']['achievedFactor']/group['baseline']['achievedFactor'])
            candidate.append(group['cap16-v2']['achievedFactor'])
        assert summary['statistics'][backend]==dict(medianPairedRatio=statistics.median(pairs),candidateMedian=statistics.median(candidate))
    add('measured/measurements.json',measured/'measurements.json')
    add('measured/summary.json',measured/'summary.json')

    functional=[]
    for backend in ('exclusive','service'):
        reference=read(root/('baseline-'+backend+'-state.json'))
        candidate=read(root/('cap16-'+backend+'-state.json'))
        assert reference==candidate and reference['endNs']==200000000
        for key in ('warmRamHex','endRamHex'):
            assert len(bytes.fromhex(reference[key]))==reference['ramBytes']
        traces=[]
        for variant in ('baseline','cap16'):
            log=root/(variant+'-'+backend+'.log')
            lines=log.read_text(encoding='utf-8').splitlines()
            result=json.loads(next(line.split('=',1)[1] for line in lines if line.startswith('checkedIrqBench=')))
            assert result['passed'] and result['stateSnapshot'] and result['interrupts']==10000
            trace=[line for line in lines if line.startswith('irqMmio=')];assert trace
            traces.append(trace)
            add('functional/'+log.name,log)
            add('functional/'+variant+'-'+backend+'-state.json',root/(variant+'-'+backend+'-state.json'))
        assert traces[0]==traces[1]
        functional.append(dict(backend=backend,mmioLines=len(traces[0]),mmioSha256=sha(('\n'.join(traces[0])+'\n').encode()),ramEqual=True))

    scheduler=ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp'
    source=scheduler.read_text(encoding='utf-8')
    old='m_continuous?std::min<uint64_t>(1,lq_clock_budget';assert source.count(old)==2
    capped=source.replace(old,'m_continuous?std::min<uint64_t>(16,lq_clock_budget')
    for variant in ('baseline','cap16-v2','coarse16','coarse16-diagnostic-v2'):
        directory=root/variant;report=read(directory/'report.json');assert report['passed']
        bindings={**report['protected'],**report['inputs']}
        assert bindings[str(scheduler)]==sha(scheduler.read_bytes())
        # Verify the generated artifacts even when the builder gained diagnostics later.
        for file,digest in report['artifacts'].items():
            assert sha(Path(file).read_bytes())==digest,file
        if variant!='baseline':
            expected=capped
            if variant!='cap16-v2':
                old='if(m_continuous){arm(std::min(horizon,edgeNs(1)));return;}'
                assert expected.count(old)==1
                expected=expected.replace(old,'if(m_continuous){arm(std::min(horizon,edgeNs(16)));return;}')
            assert (directory/'quantum.cpp').read_text(encoding='utf-8')==expected
            assert not report['productionPromotion']
        add('build/'+variant+'/report.json',directory/'report.json')
        add('build/'+variant+'/commands.json',directory/'commands.json')
        for file in directory.glob('*.cpp'):
            add('build/'+variant+'/'+file.name,file)

    diagnostic=read(root/'diagnostic-rational-results.json')
    assert diagnostic['environment']['LASECSIMUL_LQEMU_CLOCK']=='rational'
    assert len(diagnostic['runs'])==2
    for row in diagnostic['runs']:
        data=Path(row['log']).read_bytes();assert sha(data)==row['sha256'] and row['returncode']==1
        body=data.decode();assert 'clock=rational-ps' in body
        assert 'checked CPU stopped status=-105 cycles=4' in body
        assert 'checked MCU requires settled 32-bit module writes' in body
        assert 'running=0 marker=0' in body
        add('diagnostic/'+Path(row['log']).name,Path(row['log']))
    add('diagnostic/results.json',root/'diagnostic-rational-results.json')
    for backend in ('exclusive','service'):
        add('rejected/coarse16-'+backend+'.log',root/('coarse16-'+backend+'.log'))
    for name in ('build_irq_quantum_experiment.py','publish_irq_quantum_experiment.py',
                 'build_current_irq_benchmark.py','test_service_api.py'):
        add('tools/'+name,Path(__file__).with_name(name))
    add('reference/CheckedCpuScheduler.cpp',scheduler)
    add('reference/core_checked_irq_bench.cpp',ROOT/'engine/tests/core_checked_irq_bench.cpp')
    add('reference/McuComponentChecked.cpp',ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp')
    for name in ('mcu/CheckedMemoryStorage.hpp','simulation/AcceptedAccess.hpp'):
        file=ROOT/'core/src'/name
        assert bindings[str(file)]==sha(file.read_bytes())
        add('reference/'+name,file)
    evidence=dict(passed=True,measuredWindows=28,functional=functional,statistics=summary['statistics'],
        productionPromotion=False,target3xAchieved=False,fullAuditComplete=False,
        coreGraphIncludesPendingSharedMemory=True,
        registerSnapshotCompared=False,buildVerification='artifact hashes and generated scheduler source; original builder input hashes retained in receipts')
    payload['verification.json']=(json.dumps(evidence,indent=2)+'\n').encode()
    args.output.mkdir(parents=True,exist_ok=False)
    archive=args.output/'evidencias.zip'
    with ZipFile(archive,'w',compression=ZIP_DEFLATED,compresslevel=9) as bundle:
        for name,data in sorted(payload.items()):bundle.writestr(name,data)
    manifest=dict(**evidence,archive=archive.name,archiveSha256=sha(archive.read_bytes()),
        entries={name:dict(bytes=len(data),sha256=sha(data)) for name,data in sorted(payload.items())})
    (args.output/'manifesto.json').write_bytes((json.dumps(manifest,indent=2)+'\n').encode())
    print(json.dumps(dict(passed=True,entries=len(payload),archiveSha256=manifest['archiveSha256'])))


if __name__=='__main__':main()
