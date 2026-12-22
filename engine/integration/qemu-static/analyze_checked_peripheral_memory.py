"""Audit shared peripheral memory, code coherence and storage retirement.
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
    return dict(normalCases=len(normal),staleControls=len(controls),before=[1,1],after=[7,7],data=0x11223344,events=events,invalidations=ranges,retirement=True,controller='private conformance commands; STM32 DMA remains pending')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output-prefix', type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    items, campaigns, archives, canonical, proofs, matrices = {}, [], [], {}, {}, {}
    for label, count in (('first', 9), ('final', 1322)):
        dist = args.root / ('arm-core-peripheral-memory-' + label)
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
            for key in ('executables', 'linkInputs', 'etrInputs', 'slaveInputs', 'centerInputs', 'captureInputs', 'pwmInputs', 'timerInputs', 'clockInputs', 'usartInputs', 'pairInputs'):
                for artifact in result[key].values():
                    assert sha(artifact['path']) == artifact['sha256']
        campaigns.append(dict(name=dist.name, passed=True, cases=count, sha256=sha(report), sourceInputs=len(manifest), reusedObjects=len(result['unchangedObjects']), buildDurationsNs=result['buildDurationsNs']))
        archives.append(dict(path=str(dist / 'prebuild-sources.zip'), sha256=result['sourceZipSha256'], distributed=False))
    dist = args.root / 'arm-usart-model-accepted'
    model = json.loads((dist / 'report.json').read_text())
    assert model['passed']
    for row in model['sourceBindings']:
        assert sha(dist / 'inputs' / row['path']) == row['sha256']
        if Path(row['path']).suffix in ('.c', '.h') or row['path'] == 'engine/CMakeLists.txt':
            assert sha(root / row['path']) == row['sha256'], row['path']
    for command in model['commands']:
        assert command['returncode'] == 0 and sha(dist / command['log']) == command['sha256']
        items['reused-model/' + command['log']] = (dist / command['log']).read_bytes()
    for name in ('report.json', 'inputs.json', 'oracle.txt'):
        items['reused-model/' + name] = (dist / name).read_bytes()
    models = [dict(name='arm-usart-model-accepted', passed=True, reused=True, compiledInputsUnchanged=True, sha256=sha(dist / 'report.json'))]
    memory_proof = audit_memory(result, args.root / 'arm-core-peripheral-memory-final')
    compat = args.root / 'arm-core-peripheral-memory-old-compat'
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
    for name in ('analyze_checked_peripheral_memory.py', *('checked_' + k + '_oracle.py' for k in ('pwm', 'capture', 'center', 'slave', 'etr', 'link', 'usart'))):
        items[name] = Path(__file__).with_name(name).read_bytes()
    items['checked_usart_pair_oracle.py'] = Path(__file__).with_name('checked_usart_pair_oracle.py').read_bytes()
    archive = args.output_prefix.with_name(args.output_prefix.name + '-evidence.zip')
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as output:
        for name, data in items.items():
            output.writestr(name, data)
    summary = dict(passed=True, scope='Checked direct peripheral memory source: shared storage, permissions, ownership and pre-run native code invalidation; private conformance module only, no STM32 DMA controller or bus arbitration acceptance', campaigns=campaigns, models=models, memoryProof=memory_proof, timingProofs=proofs, sourceArchives=archives, historicalCompatibility=dict(passed=True, cases=2, sha256=sha(compat / 'report.json')), providerSha256=provider['dllSha256'], evidence=dict(path=str(archive), sha256=sha(archive), members=len(items)))
    args.output_prefix.with_name(args.output_prefix.name + '-campaign.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(dict(passed=True, cases=sum(c['cases'] for c in campaigns) + 2, independentModes=len(proofs), memoryProof=memory_proof)))


if __name__ == '__main__':
    main()
