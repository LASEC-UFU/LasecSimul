"""Audit owned asynchronous USART through physical Core pins and IRQs.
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output-prefix', type=Path, required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    items, campaigns, archives, canonical, proofs, matrices = {}, [], [], {}, {}, {}
    for label, count in (('first', 15), ('reset', 15), ('scheduling', 15), ('final', 1211), ('accepted', 1211)):
        dist = args.root / ('arm-core-usart-' + label)
        report = dist.with_suffix('.json')
        result = json.loads(report.read_text())
        assert result['passed'] == (label in ('scheduling', 'final', 'accepted')) and len(result['runs']) == count
        manifest = json.loads((dist / 'prebuild-sources.json').read_text())
        members = json.loads((dist / 'prebuild-source-members.json').read_text())
        assert manifest == result['sourceBindings']
        assert sha(dist / 'prebuild-sources.zip') == result['sourceZipSha256']
        with zipfile.ZipFile(dist / 'prebuild-sources.zip') as archive:
            assert set(archive.namelist()) == set(members.values())
            for path, digest in manifest.items():
                assert hashlib.sha256(archive.read(members[path])).hexdigest() == digest
                if label == 'accepted':
                    assert sha(path) == digest, path
        for path, digest in result['preserved'].items():
            assert sha(path) == digest, path
        for name in ('prebuild-sources.json', 'prebuild-source-members.json', 'prebuild-objects.json'):
            items[label + '/' + name] = (dist / name).read_bytes()
        items[label + '/report.json'] = report.read_bytes()
        for log in dist.glob('*.log'):
            items[label + '/' + log.name] = log.read_bytes()
        for index, run in enumerate(result['runs']):
            if label in ('scheduling', 'final', 'accepted'):
                assert run['passed'] and run['returncode'] == 0 and not run['timedOut']
            assert sha(dist / f'case-{index}.log') == run['logSha256']
            if label != 'accepted' or run['clock'] != 'rational':
                continue
            kind, mode = run['kind'], run['mode']
            if kind not in ('pwm', 'capture', 'center', 'slave', 'etr', 'link', 'usart') or mode in ('stop', 'ambiguous', 'bad-itr', 'bad-trc', 'trc-stop', 'dma', 'wrong-af'):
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
                oracle = importlib.import_module('checked_' + kind + '_oracle')
                trace = oracle.normalized(run)
                if key not in canonical:
                    proofs[key] = oracle.verify(trace, mode == 'compare' if kind == 'pwm' else mode)
            if key not in canonical:
                canonical[key] = trace
            assert canonical[key] == trace, (key, run['rate'], run['origin'])
        if label == 'accepted':
            expected = {(rate, origin) for rate in ('1', '1.5', '2', '2.5', '3', '0') for origin in (0, 1234)}
            trc = {'link/trc-ch' + str(c) + '-div' + str(d) for c in range(1, 5) for d in (1, 2, 4, 8)}
            trc.update('link/trc-' + name for name in ('reset', 'clock', 'gated', 'trigger'))
            assert trc <= matrices.keys()
            assert {'usart/' + m for m in ('n81', 'e72', 'o815', 'n905', 'over8', 'n82')} <= matrices.keys()
            for mode in ('stop', 'dma', 'wrong-af'):
                assert {(r['origin'], r['rate']) for r in result['runs'] if r['kind'] == 'usart' and r['mode'] == mode} == {(0, '0'), (1234, '0')}
            for key, matrix in matrices.items():
                assert matrix == expected, (key, matrix)
            for mode in ('stop', 'bad-itr', 'bad-trc', 'trc-stop'):
                assert {(r['origin'], r['rate']) for r in result['runs'] if r['kind'] == 'link' and r['mode'] == mode} == {(0, '0'), (1234, '0')}
            for path, digest in result['objects'].items():
                assert sha(path) == digest, path
            for key in ('executables', 'linkInputs', 'etrInputs', 'slaveInputs', 'centerInputs', 'captureInputs', 'pwmInputs', 'timerInputs', 'clockInputs', 'usartInputs'):
                for artifact in result[key].values():
                    assert sha(artifact['path']) == artifact['sha256']
        campaigns.append(dict(name=dist.name, passed=result['passed'], cases=count, sha256=sha(report), sourceInputs=len(manifest), reusedObjects=len(result['unchangedObjects']), buildDurationsNs=result['buildDurationsNs']))
        archives.append(dict(path=str(dist / 'prebuild-sources.zip'), sha256=result['sourceZipSha256'], distributed=False))
    models = []
    for label in ('first', 'final', 'accepted'):
        dist = args.root / ('arm-usart-model-' + label)
        model = json.loads((dist / 'report.json').read_text())
        assert model['passed'] and len(model['commands']) == 14
        for row in model['sourceBindings']:
            assert sha(dist / 'inputs' / row['path']) == row['sha256']
            if label == 'accepted':
                assert sha(root / row['path']) == row['sha256'], row['path']
        for command in model['commands']:
            assert command['returncode'] == 0 and sha(dist / command['log']) == command['sha256']
            items['model-' + label + '/' + command['log']] = (dist / command['log']).read_bytes()
        for name in ('report.json', 'inputs.json', 'oracle.txt'):
            items['model-' + label + '/' + name] = (dist / name).read_bytes()
        models.append(dict(name=label, passed=True, sha256=sha(dist / 'report.json')))
    # Retain the earlier harness misuse: the new UART executable has no
    # explicit 'unsupported' mode. Common clock startup owns that scenario.
    failed_compat = args.root / 'arm-core-usart-old-compat'
    failed = json.loads((failed_compat / 'report.json').read_text())
    assert not failed['passed'] and len(failed['runs']) == 2
    for index, run in enumerate(failed['runs']):
        assert not run['passed'] and run['returncode'] == 1 and '!refused' in run['output']
        assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
        assert sha(failed_compat / f'case-{index}.log') == run['logSha256']
        items[f'old-provider-uart-harness/case-{index}.log'] = (failed_compat / f'case-{index}.log').read_bytes()
    items['old-provider-uart-harness/report.json'] = (failed_compat / 'report.json').read_bytes()
    compat = args.root / 'arm-core-usart-old-compat-clock'
    old = json.loads((compat / 'report.json').read_text())
    assert old['passed'] and len(old['runs']) == 2
    assert sha(old['dll']) == old['dllSha256'] and sha(old['executable']) == old['executableSha256']
    assert old['executableSha256'] == result['executables']['checked_stm32_clock_test']['sha256']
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
    first_proof = args.root / 'arm-core-usart-scheduling-oracle.json'
    first_data = json.loads(first_proof.read_text())
    assert first_data['passed'] and len(first_data['proofs']) == 6
    assert first_data['oracleSha256'] == sha(Path(__file__).with_name('checked_usart_oracle.py'))
    for mode, proof in first_data['proofs'].items():
        assert proof == json.loads(json.dumps(proofs['usart/' + mode])), mode
    items['scheduling/independent-oracle.json'] = first_proof.read_bytes()
    for name in ('analyze_checked_stm32_usart.py', *('checked_' + k + '_oracle.py' for k in ('pwm', 'capture', 'center', 'slave', 'etr', 'link', 'usart'))):
        items[name] = Path(__file__).with_name(name).read_bytes()
    archive = args.output_prefix.with_name(args.output_prefix.name + '-evidence.zip')
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as output:
        for name, data in items.items():
            output.writestr(name, data)
    summary = dict(passed=True, scope='Experimental USART2 async physical loopback through Core, descriptor AF/IRQ/PCLK and nominal single-center RX; no IDLE, special serial modes, DMA, silicon equivalence, UI monitor or sustained throughput acceptance', campaigns=campaigns, models=models, timingProofs=proofs, sourceArchives=archives, historicalCompatibility=dict(passed=True, cases=2, sha256=sha(compat / 'report.json')), providerSha256=provider['dllSha256'], evidence=dict(path=str(archive), sha256=sha(archive), members=len(items)))
    args.output_prefix.with_name(args.output_prefix.name + '-campaign.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(dict(passed=True, cases=sum(c['cases'] for c in campaigns) + 4, independentModes=len(proofs), usartModes=sum(k.startswith('usart/') for k in proofs))))


if __name__ == '__main__':
    main()
