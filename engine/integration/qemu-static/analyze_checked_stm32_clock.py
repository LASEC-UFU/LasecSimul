"""Audit transactional RCC/Core traces, frozen inputs and immutable providers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
import zipfile
from collections import Counter
from fractions import Fraction
from pathlib import Path


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output-prefix', type=Path, required=True)
    args = parser.parse_args()
    items, reports, frozen = {}, [], []
    total = 0
    final = None
    instant, hz = Fraction(0), 16000000
    expected = []
    ready_due = 813 + 1000 + 2000
    switched = False
    for cycle in range(1, 104):
        instant += Fraction(10**9, hz)
        edge = -(-instant.numerator // instant.denominator)
        if not switched and edge >= ready_due:
            hz, switched = 168000000, True
            expected.append((hz, edge))
        if cycle in (85, 91, 97):
            hz = {85: 84000000, 91: 8000000, 97: 16000000}[cycle]
            expected.append((hz, edge))
    assert expected == [(168000000, 3813), (84000000, 3956), (8000000, 4027), (16000000, 4777)]
    for label in ('first', 'boundary', 'final', 'accepted'):
        dist = args.root / ('arm-core-clock-' + label)
        path = dist.with_suffix('.json')
        result = json.loads(path.read_text())
        items[label + '/report.json'] = path.read_bytes()
        manifest = json.loads((dist / 'prebuild-sources.json').read_text())
        members = json.loads((dist / 'prebuild-source-members.json').read_text())
        assert result['sourceBindings'] == manifest
        assert sha(dist / 'prebuild-sources.zip') == result['sourceZipSha256']
        with zipfile.ZipFile(dist / 'prebuild-sources.zip') as archive:
            assert set(archive.namelist()) == set(members.values())
            for name, digest in manifest.items():
                assert hashlib.sha256(archive.read(members[name])).hexdigest() == digest, name
        frozen.append({'path': str(dist / 'prebuild-sources.zip'), 'sha256': result['sourceZipSha256'], 'distributed': False})
        for name in ('prebuild-sources.json', 'prebuild-source-members.json', 'prebuild-objects.json'):
            items[label + '/' + name] = (dist / name).read_bytes()
        for log in dist.glob('*.log'):
            items[label + '/' + log.name] = log.read_bytes()
        for artifact in result['executables'].values():
            assert sha(artifact['path']) == artifact['sha256']
        for key in ('gpioFirmware', 'extiFirmware', 'rccFirmware', 'rccFaultFirmware', 'frequencyFirmware'):
            assert sha(result[key]['path']) == result[key]['sha256']
        for artifact in result['clockInputs'].values():
            assert sha(artifact['path']) == artifact['sha256']
        for name, digest in result['preserved'].items():
            assert sha(name) == digest, name
        assert sha(result['dll']) == result['dllSha256']
        before = json.loads((dist / 'prebuild-objects.json').read_text())
        assert result['unchangedObjects'] == {name: digest for name, digest in before.items() if result['objects'].get(name) == digest}
        for i, run in enumerate(result['runs']):
            log = dist / f'case-{i}.log'
            assert sha(log) == run['logSha256'] and log.read_bytes().decode(errors='replace') == run['output']
            assert not run['timedOut']
            if label == 'first' and i == 2:
                assert not run['passed'] and run['returncode'] == 1
                assert 'checked RCC clock transaction refused: -11' in run['output']
            else:
                assert run['passed'] and run['returncode'] == 0
        if label == 'first':
            assert not result['passed'] and len(result['runs']) == 4
        else:
            assert result['passed']
        if label in ('final', 'accepted'):
            final = result
            assert len(result['runs']) == 195
            assert Counter(run['kind'] for run in result['runs']) == {'clock-ip': 1, 'clock': 30, 'frequency': 14, 'rcc-ip': 1, 'rcc': 14, 'exti-ip': 1, 'exti': 14, 'gpio-ip': 1, 'gpio': 14, 'cold': 1, 'file-mcu': 16, 'ipc': 12, 'mcu': 18, 'continuous': 14, 'driver': 28, 'session': 14, 'scheduler': 1, 'legacy-mcu': 1}
            if label == 'accepted':
                for name, digest in manifest.items():
                    assert sha(name) == digest, name
                for name, digest in result['objects'].items():
                    assert sha(name) == digest, name
            wanted = {('rational', rate, mode, origin) for rate in ('1', '1.5', '2', '2.5', '3', '0') for mode in ('normal', 'irq') for origin in (0, 1000)}
            wanted |= {('legacy', '0', 'normal', origin) for origin in (0, 1000)}
            wanted |= {('rational', '0', mode, origin) for origin in (0, 1000) for mode in ('stop', 'bad-pll')}
            clock_runs = [run for run in result['runs'] if run['kind'] == 'clock']
            assert {(r['clock'], r['rate'], r['mode'], r['origin']) for r in clock_runs} == wanted
            for run in clock_runs:
                output, origin = run['output'], run['origin']
                assert 'leases=retired' in output and 'RCU callbacks drained and thread joined; pending=0' in output
                if run['clock'] == 'legacy':
                    assert 'startup=unsupported' in output
                elif run['mode'] == 'normal':
                    match = re.search(r'clockTrace=(\S+)', output)
                    assert match and match[1] == ''.join(f'{hz}@{origin + ns},' for hz, ns in expected)
                    assert 'pins=4 irq=0 systick=0' in output
                elif run['mode'] == 'irq':
                    assert f'clockTrace=168000000@{origin+4250},' in output
                    assert f'readyTrace=1@{origin+2250},' in output and f'1@{origin+4250},' in output
                    assert 'pins=0 irq=1 systick=1' in output
                elif run['mode'] == 'stop':
                    assert 'stopBeforeReady=1 deadlines=cancelled staleCallbacks=inert' in output
                else:
                    assert 'invalidPll=refused registers=unpublished health=faulted' in output
        total += len(result['runs'])
        reports.append({'label': label, 'sha256': sha(path), 'passed': result['passed'], 'cases': len(result['runs'])})
    provider_path = args.root / 'arm-frequency-library.json'
    provider = json.loads(provider_path.read_text())
    assert final['dllSha256'] == provider['dllSha256'] and provider['passed']
    for name, digest in provider['sourceBindings'].items():
        assert sha(name) == digest, name
    items['provider/report.json'] = provider_path.read_bytes()
    failed_compat = args.root / 'arm-core-clock-old-compat'
    failed = json.loads((failed_compat / 'report.json').read_text())
    assert not failed['passed'] and len(failed['runs']) == 2
    items['old-provider-initial/report.json'] = (failed_compat / 'report.json').read_bytes()
    for i, run in enumerate(failed['runs']):
        assert not run['passed'] and run['returncode'] == 1 and '!refused' in run['output']
        assert sha(failed_compat / f'case-{i}.log') == run['logSha256']
        assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
        items[f'old-provider-initial/case-{i}.log'] = (failed_compat / f'case-{i}.log').read_bytes()
    total += len(failed['runs'])
    compat = args.root / 'arm-core-clock-old-accepted'
    old = json.loads((compat / 'report.json').read_text())
    assert old['passed'] and old['historicalProvider'] and len(old['runs']) == 2
    assert sha(old['dll']) == old['dllSha256'] and sha(old['executable']) == old['executableSha256']
    for i, run in enumerate(old['runs']):
        assert run['passed'] and run['returncode'] == 0 and sha(compat / f'case-{i}.log') == run['logSha256']
        assert 'startup=unsupported leases=retired' in run['output']
        assert 'RCU callbacks drained and thread joined; pending=0' in run['output']
        items[f'old-provider/case-{i}.log'] = (compat / f'case-{i}.log').read_bytes()
    items['old-provider/report.json'] = (compat / 'report.json').read_bytes()
    total += len(old['runs'])
    items['analyzer.py'] = Path(__file__).read_bytes()
    archive = args.output_prefix.with_name(args.output_prefix.name + '-evidence.zip')
    assert not archive.exists()
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as target:
        for name, data in items.items():
            target.writestr(name, data)
    result = {'passed': True, 'finalCoreCases': 195, 'newClockCases': 31, 'regressions': 164, 'retainedCases': total,
              'reports': reports, 'unchangedObjects': len(final['unchangedObjects']), 'localFrozenInputs': frozen,
              'independentClockTrace': expected, 'dllSha256': final['dllSha256'], 'oldProviderCases': 2,
              'archive': archive.name, 'archiveSha256': sha(archive),
              'members': {name: hashlib.sha256(data).hexdigest() for name, data in items.items()},
              'limitations': ['Nominal configurable readiness, not analog oscillator accuracy',
                              'Fractional physical Hz explicitly refused by integer-Hz native capability',
                              'No FLASH/VOS/CSS/RTC/PLLI2S/low-power or full peripheral support',
                              'No complete global lifecycle/unload, license clearance, sustained throughput or full-board acceptance']}
    args.output_prefix.with_name(args.output_prefix.name + '-campaign.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps({'passed': True, 'retainedCases': total, 'archiveBytes': archive.stat().st_size}))


if __name__ == '__main__':
    main()
