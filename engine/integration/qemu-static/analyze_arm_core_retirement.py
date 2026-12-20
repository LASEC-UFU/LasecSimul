"""Check the ARM core-device retirement campaign against frozen runtime inputs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import re
import zipfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
    inputs, reports = {}, {}
    for suffix in ('disabled', 'final-normal', 'final-keep-timer', 'final-keep-clock',
                   'final-open-gate', 'final-keep-bus'):
        path = Path(str(args.prefix) + '-' + suffix + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        inputs[str(path)] = sha(path)
        reports[suffix] = data
    normal = reports['final-normal']
    for data in reports.values():
        assert data['baseIdentity'] == normal['baseIdentity']
        assert data['baseObjectsSha256'] == normal['baseObjectsSha256']
        assert data['inventorySha256'] == normal['inventorySha256']
        if data['control'] != 'normal':
            assert all(r['returncode'] != 0 and r['expectedFault'] in r['output'] for r in data['runs'])
    expected = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    for suffix in ('disabled', 'final-normal'):
        for run in reports[suffix]['runs']:
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', run['output'])]
            assert measured == expected
            assert run['devicesRetired'] == (suffix == 'final-normal')
            assert run['checks'] == (10127 if suffix == 'final-normal' else 77)
    archive_path = Path(str(args.prefix) + '-source.zip')
    assert not archive_path.exists(), 'never overwrite frozen evidence'
    frozen = {}
    with zipfile.ZipFile(archive_path, 'w', zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(args.prefix.parent.glob(args.prefix.name + '-*.json')):
            data = json.loads(path.read_text())
            if 'sourceBindings' not in data:
                continue
            dist = Path(data['linkCommand'][-1]).parent
            for source, digest in data['sourceBindings'].items():
                snapshot = dist / 'source-snapshot' / Path(source).name
                assert sha(snapshot) == digest
                target = path.stem + '/' + snapshot.name
                archive.write(snapshot, target)
                frozen[target] = digest
    result = dict(passed=True, inputs=inputs, mmioNs=expected, controls=4,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='Core-device producer/registration/mapping quiescence, two clocks, same Thumb/MMIO oracle and four detected controls. CPU/AS/TCG/backing/RCU and partial-realization rollback remain outside this acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM core-device retirement campaign:', result['passed'], 'MMIO ns:', expected)


if __name__ == '__main__':
    main()
