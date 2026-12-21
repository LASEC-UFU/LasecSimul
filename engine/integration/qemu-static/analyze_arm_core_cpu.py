"""Validate stopped-owner CPU retirement against raw observations and inputs.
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
    suffixes = ('after-free-seeded', 'after-free-translated', 'final-owner-retained',
                'final-disabled', 'final-cpu-skip-flush', 'final-cpu-keep-registration',
                'final-cpu-early-completion', 'final-cpu-skip-mpu')
    reports, inputs = {}, {}
    for suffix in suffixes:
        path = Path(str(args.prefix) + '-' + suffix + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        reports[suffix] = data
        inputs[str(path)] = sha(path)
    normal = reports['after-free-seeded']
    for data in reports.values():
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[key] == normal[key]
        if data['control'] != 'normal':
            assert all(r['returncode'] and r['expectedFault'] in r['output'] for r in data['runs'])
    expected = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    for suffix, checks in (('after-free-seeded', 10195), ('after-free-translated', 10188),
                           ('final-owner-retained', 10159), ('final-disabled', 77)):
        data = reports[suffix]
        for run in data['runs']:
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', run['output'])]
            assert measured == expected and run['checks'] == checks
            assert run['cpuFreed'] == suffix.startswith('after-free')
    translated_counts = []
    for run in reports['after-free-translated']['runs']:
        counts = re.findall(r'\[LQEMU_CORE_TB_RETIRE\] before=(\d+) after=(\d+)', run['output'])
        assert len(counts) == 1 and int(counts[0][0]) > 0 and int(counts[0][1]) == 0
        translated_counts.append(dict(clock=run['clock'], before=int(counts[0][0]), after=0))
    archive_path = Path(str(args.prefix) + '-source.zip')
    assert not archive_path.exists(), 'never overwrite frozen evidence'
    frozen, history = {}, {}
    with zipfile.ZipFile(archive_path, 'w', zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(args.prefix.parent.glob(args.prefix.name + '-*.json')):
            data = json.loads(path.read_text())
            if 'sourceBindings' not in data:
                continue
            dist = Path(data['linkCommand'][-1]).parent
            history[str(path)] = dict(sha256=sha(path), passed=data['passed'])
            for source, digest in data['sourceBindings'].items():
                snapshot = dist / 'source-snapshot' / Path(source).name
                assert sha(snapshot) == digest
                target = path.stem + '/' + snapshot.name
                archive.write(snapshot, target)
                frozen[target] = digest
    result = dict(passed=True, inputs=inputs, history=history, mmioNs=expected,
                  translatedBlocks=translated_counts, detectedControls=4,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='One bootstrap Cortex-M4F: owner return, real TB table emptied, CPU/VMState/GDB unregistered, TLB/cache retired, MPU and aligned CPU object freed after held RCU reader; late run/exit rejected after actual free. Prior paths unchanged. Global TCG contexts/JIT, graph/backing, partial-realization rollback, restart and public backend remain unaccepted.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM CPU retirement campaign:', result['passed'], translated_counts)


if __name__ == '__main__':
    main()
