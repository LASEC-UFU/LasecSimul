"""Audit DMA burst firmware, independent nominal IRQs and retained Core regressions.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import importlib
import json
import re
import zipfile
from pathlib import Path


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def audit_memory(result, dist):
    normal, controls = {}, {}
    for run in result['runs']:
        if run['kind'] == 'memory-bus':
            assert 'bindRollback=1 retirement=1' in run['output']
        if run['kind'] != 'peripheral-memory' or run['clock'] != 'rational':
            continue
        if run['mode'] in ('stop', 'bad-bind'):
            if run['mode'] == 'stop':
                assert 'code=cancelled leases=retired' in run['output']
            else:
                assert 'binding=refused native=unstarted leases=retired' in run['output']
            continue
        values = [int(v) for v in re.search(r'^memoryRam=(.*)$', run['output'], re.M).group(1).strip().strip(',').split(',')]
        # The native harness prints elapsed nanoseconds, already relative to origin.
        events = [(int(command), int(at)) for command, at in (r.split('@') for r in re.search(r'^memoryEvents=(.*)$', run['output'], re.M).group(1).strip().strip(',').split(','))]
        ranges = [tuple(map(int,r.split(':'))) for r in re.search(r'^memoryInvalidations=(.*)$', run['output'], re.M).group(1).strip().strip(',').split(',')]
        stale = run['mode'] == 'omit-invalidate'
        assert values == [1,1,1 if stale else 7,1 if stale else 7,0x11223344,0x5a]
        assert events == [(1,1313),(2,2125),(4,2438)]
        assert ranges == [(0x20001000,2),(0x21001000,2),(0x20002004,4),(0x21002004,4)]
        (controls if stale else normal)[run['rate'],run['origin']] = values
    assert set(normal) == {(rate,origin) for rate in ('1','1.5','2','2.5','3','0') for origin in (0,1234)}
    assert set(controls) == {('0',0),('0',1234)}
    assert {(r['rate'],r['origin']) for r in result['runs'] if r['kind']=='peripheral-memory' and r['clock']=='rational' and r['mode']=='stop'} == set(normal)
    artifact = result['peripheralMemoryFirmware']
    assert sha(artifact['path']) == artifact['sha256']
    return dict(normalCases=len(normal),staleControls=len(controls),before=[1,1],after=[7,7],data=0x11223344,events=events,invalidations=ranges,retirement=True,controller='private memory-bus conformance module; actual DMA2 audited separately')



def audit_error(run):
    from fractions import Fraction
    from checked_dma_oracle import line
    output = run['output']
    assert 'bus=denied TEIF=1' in output
    assert 'dmaCold=clockRollback,gate,resume,reset,noLateWrite' in output
    assert [int(v) for v in line(output, 'dmaRam').split(',')] == [1,1,7,7,0x5a]
    assert [int(v) for v in line(output, 'dmaData').split(',')] == [0]*16
    programs = [tuple(map(int,r.split(':'))) for r in line(output,'dmaPrograms').split(',')]
    events = [tuple(map(int,re.fullmatch(r'(\d+):(\d+)@(\d+)',r).groups())) for r in line(output,'dmaIrqs').split(',')]
    assert len(programs)==2 and len(events)==4
    fault=int(run['mode'][5:])
    for number, (start,cr,count,source,destination,fcr) in enumerate(programs):
        assert cr==0x5695 and count==16 and fcr==0x27
        if not number:
            assert 0x08000000<=source<0x08100000 and destination==0x20001000
            beats=32
        else:
            assert source=={1:0x10000000,2:0x20002000,3:0x40020000,4:0x20002001}[fault]
            assert destination==(0x08000000 if fault==2 else 0x20002100)
            beats=5 if fault==2 else 1
        phase=Fraction(start*16000000,1000000000)
        end=Fraction((phase.numerator//phase.denominator+beats)*1000000000,16000000)
        due=(end.numerator+end.denominator-1)//end.denominator
        assert events[2*number]==(70,1,due)
        assert events[2*number+1][0:2]==(70,0) and events[2*number+1][2]>due
    return dict(programs=programs,events=events,fault=fault,nominal=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output-prefix', type=Path, required=True)
    parser.add_argument('--campaign-prefix', default='arm-core-usart-burst')
    parser.add_argument('--focused-label', default='first')
    parser.add_argument('--focused-cases', type=int, default=8)
    parser.add_argument('--final-cases', type=int, default=1787)
    parser.add_argument('--model-name', default='arm-burst-dma-model-accepted')
    parser.add_argument('--model-commands', type=int, default=20)
    args = parser.parse_args(argv)
    root = Path(__file__).resolve().parents[3]
    items, campaigns, archives, canonical, proofs, matrices = {}, [], [], {}, {}, {}
    for label, count in ((args.focused_label, args.focused_cases), ('final', args.final_cases)):
        dist = args.root / (args.campaign_prefix + '-' + label)
        report = dist.with_suffix('.json')
        result = json.loads(report.read_text())
        assert result['passed'] and len(result['runs']) == count
        manifest = json.loads((dist / 'prebuild-sources.json').read_text())
        members = json.loads((dist / 'prebuild-source-members.json').read_text())
        assert manifest == result['sourceBindings']
        assert sha(dist / 'prebuild-sources.zip') == result['sourceZipSha256']
        with zipfile.ZipFile(dist / 'prebuild-sources.zip') as archive:
            assert set(archive.namelist()) == set(members.values())
            for path, digest in manifest.items():
                assert hashlib.sha256(archive.read(members[path])).hexdigest() == digest
                if label == 'final':
                    assert sha(path) == digest, path
        for path, digest in result['preserved'].items():
            assert sha(path) == digest, path
        for name in ('prebuild-sources.json', 'prebuild-source-members.json', 'prebuild-objects.json'):
            items[label + '/' + name] = (dist / name).read_bytes()
        items[label + '/report.json'] = report.read_bytes()
        for log in dist.glob('*.log'):
            items[label + '/' + log.name] = log.read_bytes()
        for index, run in enumerate(result['runs']):
            assert run['passed'] and run['returncode'] == 0 and not run['timedOut']
            assert sha(dist / f'case-{index}.log') == run['logSha256']
            if label != 'final' or run['clock'] != 'rational':
                continue
            kind, mode = run['kind'], run['mode']
            if kind not in ('pwm', 'capture', 'center', 'slave', 'etr', 'link', 'usart', 'pair') or mode in ('stop', 'ambiguous', 'bad-itr', 'bad-trc', 'trc-stop', 'dma', 'wrong-af'):
                continue
            key = kind + '/' + mode
            matrices.setdefault(key, set()).add((run['rate'], run['origin']))
            if mode == 'binding':
                match = re.search(r'bindingClear=(\d+) bindingHigh=(\d+) bindingLow=(\d+) granularityNs=1', run['output'])
                assert match
                clear, high, low = map(int, match.groups())
                assert high < clear <= low <= clear + 1
                trace = (clear, high, low)
                proofs[key] = dict(clearNs=clear, highNs=high, lowNs=low, granularityNs=1)
            else:
                oracle = importlib.import_module('checked_usart_pair_oracle' if kind == 'pair' else 'checked_' + kind + '_oracle')
                trace = oracle.normalized(run)
                if key not in canonical:
                    proofs[key] = oracle.verify(trace, mode == 'compare' if kind == 'pwm' else mode)
            if key not in canonical:
                canonical[key] = trace
            assert canonical[key] == trace, (key, run['rate'], run['origin'])
        if label == 'final':
            expected = {(rate, origin) for rate in ('1', '1.5', '2', '2.5', '3', '0') for origin in (0, 1234)}
            trc = {'link/trc-ch' + str(c) + '-div' + str(d) for c in range(1, 5) for d in (1, 2, 4, 8)}
            trc.update('link/trc-' + name for name in ('reset', 'clock', 'gated', 'trigger'))
            assert trc <= matrices.keys()
            assert {'pair/' + m for m in ('n81', 'e72', 'o815', 'n905', 'over8', 'n82')} <= matrices.keys()
            for mode in ('stop', 'ambiguous', 'wrong-af'):
                assert {(r['origin'], r['rate']) for r in result['runs'] if r['kind'] == 'pair' and r['mode'] == mode} == {(0, '0'), (1234, '0')}
            for key, matrix in matrices.items():
                assert matrix == expected, (key, matrix)
            for mode in ('stop', 'bad-itr', 'bad-trc', 'trc-stop'):
                assert {(r['origin'], r['rate']) for r in result['runs'] if r['kind'] == 'link' and r['mode'] == mode} == {(0, '0'), (1234, '0')}
            for path, digest in result['objects'].items():
                assert sha(path) == digest, path
            for key in ('executables', 'linkInputs', 'etrInputs', 'slaveInputs', 'centerInputs', 'captureInputs', 'pwmInputs', 'timerInputs', 'clockInputs', 'usartInputs', 'pairInputs', 'dmaInputs', 'usartDmaInputs', 'burstInputs'):
                for artifact in result[key].values():
                    assert sha(artifact['path']) == artifact['sha256']
        campaigns.append(dict(name=dist.name, passed=True, cases=count, sha256=sha(report), sourceInputs=len(manifest), reusedObjects=len(result['unchangedObjects']), buildDurationsNs=result['buildDurationsNs']))
        archives.append(dict(path=str(dist / 'prebuild-sources.zip'), sha256=result['sourceZipSha256'], distributed=False))
    models = []
    model_dist = args.root / args.model_name
    model = json.loads((model_dist / 'report.json').read_text())
    assert model['passed'] and len(model['commands']) == args.model_commands
    assert sha(model['compiler']['path']) == model['compiler']['sha256']
    for path, digest in model['sourceBindings'].items():
        assert sha(root / path) == digest, path
        assert sha(model_dist / path) == digest, path
    for command in model['commands']:
        assert command['returncode'] == 0
        assert sha(model_dist / command['log']) == command['sha256']
        items['model/' + command['log']] = (model_dist / command['log']).read_bytes()
    items['model/report.json'] = (model_dist / 'report.json').read_bytes()
    models.append(dict(name=args.model_name, passed=True, compiler='GCC -O0/-O2; flags retained in command records', sha256=sha(model_dist / 'report.json')))
    memory_proof = audit_memory(result, args.root / (args.campaign_prefix + '-final'))
    from checked_dma_oracle import verify as verify_dma
    dma_proofs, dma_traces, dma_matrices = {}, {}, {}
    for run in result['runs']:
        if run['kind'] != 'dma' or run['clock'] != 'rational' or run['mode'] == 'stop':
            continue
        proof = audit_error(run) if run['mode'].startswith('error') else verify_dma(run)
        mode = run['mode']
        dma_matrices.setdefault(mode,set()).add((run['rate'],run['origin']))
        if mode not in dma_traces:
            dma_traces[mode] = proof
        assert dma_traces[mode] == proof
        dma_proofs[mode] = proof
    assert set(dma_matrices) == {'pack'+str(p)+str(m) for p in range(3) for m in range(3)} | {'error'+str(n) for n in range(1,5)} | {'clock'}
    expected = {(rate, origin) for rate in ('1','1.5','2','2.5','3','0') for origin in (0,1234)}
    assert all(matrix == expected for matrix in dma_matrices.values())
    assert {(r['rate'],r['origin']) for r in result['runs'] if r['kind']=='dma' and r['mode']=='stop'} == expected
    from checked_usart_dma_oracle import verify as verify_serial
    serial_proofs, serial_matrices = {}, {}
    for run in result['runs']:
        if run['kind'] != 'usart-dma' or run['clock'] != 'rational' or run['mode'] == 'stop':
            continue
        proof = verify_serial(run)
        mode = run['mode']
        if mode not in serial_proofs:
            serial_proofs[mode] = proof
        assert serial_proofs[mode] == proof, (mode,run['rate'],run['origin'])
        serial_matrices.setdefault(mode,set()).add((run['rate'],run['origin']))
    assert set(serial_matrices) == {'direct','fifo','wide','alt','circular','double','wrong','badpar','mb4','mb8','mb4-circular','mb4-double'}
    assert all(matrix == expected for matrix in serial_matrices.values())
    assert {(r['rate'],r['origin']) for r in result['runs'] if r['kind']=='usart-dma' and r['mode']=='stop'} == expected
    compat = args.root / (args.campaign_prefix + '-old-compat')
    old = json.loads((compat / 'report.json').read_text())
    assert old['passed'] and len(old['runs']) == 2
    assert sha(old['dll']) == old['dllSha256'] and sha(old['executable']) == old['executableSha256']
    for index, run in enumerate(old['runs']):
        assert run['passed'] and 'startup=unsupported leases=retired' in run['output']
        assert sha(compat / f'case-{index}.log') == run['logSha256']
        items[f'old-provider/case-{index}.log'] = (compat / f'case-{index}.log').read_bytes()
    items['old-provider/report.json'] = (compat / 'report.json').read_bytes()
    provider = json.loads((args.root / 'arm-frequency-library.json').read_text())
    assert sha(provider['dll']) == provider['dllSha256'] == result['dllSha256']
    for path, digest in provider['sourceBindings'].items():
        assert sha(path) == digest, path
    items['provider.json'] = (args.root / 'arm-frequency-library.json').read_bytes()
    for name in ('analyze_checked_usart_dma.py', 'checked_usart_dma_oracle.py', 'analyze_checked_stm32_dma.py', 'analyze_checked_peripheral_memory.py', 'checked_dma_oracle.py', 'test_checked_dma_model.py', *('checked_' + k + '_oracle.py' for k in ('pwm', 'capture', 'center', 'slave', 'etr', 'link', 'usart'))):
        items[name] = Path(__file__).with_name(name).read_bytes()
    items['checked_usart_pair_oracle.py'] = Path(__file__).with_name('checked_usart_pair_oracle.py').read_bytes()
    experiments = []
    for label in ('first','second','third'):
        dist=args.root/('arm-burst-dma-model-'+label)
        trial=json.loads((dist/'report.json').read_text())
        assert not trial['passed']
        for path,digest in trial['sourceBindings'].items():
            assert sha(dist/path)==digest
        for command in trial['commands']:
            assert sha(dist/command['log'])==command['sha256']
            items['experiments/'+label+'/'+command['log']]=(dist/command['log']).read_bytes()
        items['experiments/'+label+'/report.json']=(dist/'report.json').read_bytes()
        experiments.append(dict(name=dist.name,passed=False,accepted=False,sha256=sha(dist/'report.json')))
    from checked_dma_burst_oracle import verify as verify_burst,CONFIGS
    burst_proofs,burst_matrices={},{}
    for run in result['runs']:
        if run['kind']!='dma-burst' or run['clock']!='rational' or run['mode']=='stop':continue
        proof=verify_burst(run);mode=run['mode']
        if mode not in burst_proofs:burst_proofs[mode]=proof
        assert burst_proofs[mode]==proof,(mode,run['rate'],run['origin'])
        burst_matrices.setdefault(mode,set()).add((run['rate'],run['origin']))
    assert set(burst_matrices)==set(CONFIGS)
    assert all(matrix==expected for matrix in burst_matrices.values())
    assert {(r['rate'],r['origin']) for r in result['runs'] if r['kind']=='dma-burst' and r['mode']=='stop'}==expected
    for name in ('analyze_checked_usart_burst.py','analyze_checked_dma_burst.py','checked_dma_burst_oracle.py'):
        items[name]=Path(__file__).with_name(name).read_bytes()
    archive = args.output_prefix.with_name(args.output_prefix.name + '-evidence.zip')
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as output:
        for name, data in items.items():
            output.writestr(name, data)
    summary = dict(passed=True, scope='Nominal STM32F405 DMA1 USART2/3 full duplex via physical Core wires and descriptor requests; direct/FIFO/9-bit/alternative/circular/double-buffer modes; retains DMA2 M2M; INCR4/8/16 M2M bursts, tails and FIFO refusal; INCR4/8 memory bursts with USART physical wires, circular and DBM; other peripherals, bus contention and silicon latency remain pending', campaigns=campaigns, experiments=experiments, models=models, memoryProof=memory_proof, burstProofs=burst_proofs, dmaProofs=dma_proofs, usartDmaProofs=serial_proofs, timingProofs=proofs, sourceArchives=archives, historicalCompatibility=dict(passed=True, cases=2, sha256=sha(compat / 'report.json')), providerSha256=provider['dllSha256'], evidence=dict(path=str(archive), sha256=sha(archive), members=len(items)))
    args.output_prefix.with_name(args.output_prefix.name + '-campaign.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(dict(passed=True, cases=sum(c['cases'] for c in campaigns) + 2, independentModes=len(proofs), dmaModes=len(dma_proofs), usartDmaModes=len(serial_proofs), burstModes=len(burst_proofs))))


if __name__ == '__main__':
    main()
