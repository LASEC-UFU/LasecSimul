"""Audit same-time accepted-input publication and the complete timer regressions.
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
    items, campaigns, archives, proofs, canonical, matrices = {}, [], [], {}, {}, {}
    for label, count in (('first', 874), ('final', 886)):
        dist = args.root / ('arm-core-accepted-boundary-' + label)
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
            if label != 'final':
                continue
            if run['kind'] == 'scheduler':
                assert 'publicationAfterSettle=1' in run['output']
                assert 'publicationWithheld=1 sampleRetained=1' in run['output']
            if run['clock'] != 'rational' or run['kind'] not in ('pwm', 'capture', 'center', 'slave', 'etr', 'link'):
                continue
            mode, kind = run['mode'], run['kind']
            if mode in ('stop', 'ambiguous', 'bad-itr'):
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
        if label == 'final':
            expected = {(rate, origin) for rate in ('1', '1.5', '2', '2.5', '3', '0') for origin in (0, 1234)}
            assert 'etr/binding' in matrices
            for key, matrix in matrices.items():
                assert matrix == expected, (key, matrix)
            for path, digest in result['objects'].items():
                assert sha(path) == digest, path
            for executable in result['executables'].values():
                assert sha(executable['path']) == executable['sha256']
            assert result['buildCommands'][-1][-1] == 'checked_mcu_campaign'
        campaigns.append(dict(name=dist.name, cases=count, passed=True, sha256=sha(report),
                              reusedObjects=len(result['unchangedObjects']), sourceInputs=len(manifest),
                              buildDurationsNs=result.get('buildDurationsNs')))
        archives.append(dict(path=str(dist / 'prebuild-sources.zip'), sha256=result['sourceZipSha256'], distributed=False))
    compat = args.root / 'arm-core-accepted-boundary-old-compat'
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
    for name in ('analyze_checked_accepted_inputs.py', *('checked_' + k + '_oracle.py' for k in ('pwm', 'capture', 'center', 'slave', 'etr', 'link'))):
        items[name] = Path(__file__).with_name(name).read_bytes()
    archive = args.output_prefix.with_name(args.output_prefix.name + '-evidence.zip')
    with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED) as output:
        for name, data in items.items():
            output.writestr(name, data)
    summary = dict(passed=True, scope='Accepted electrical inputs reconciled before instruments and settled CPU timers; experimental STM32 circuit evidence, no silicon or sustained throughput acceptance',
                   campaigns=campaigns, timingProofs=proofs, sourceArchives=archives,
                   historicalCompatibility=dict(passed=True, cases=2, sha256=sha(compat / 'report.json')),
                   providerSha256=provider['dllSha256'],
                   evidence=dict(path=str(archive), sha256=sha(archive), members=len(items)))
    args.output_prefix.with_name(args.output_prefix.name + '-campaign.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(dict(passed=True, cases=sum(c['cases'] for c in campaigns)+2, independentModes=len(proofs), binding=proofs['etr/binding'])))


if __name__ == '__main__':
    main()
