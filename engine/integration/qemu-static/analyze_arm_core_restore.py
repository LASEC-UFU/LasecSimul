"""Verify owned CPU-state application and native byte roundtrips on private ARM.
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
    cases = ('normal', 'translated', 'restore-skip-regs', 'restore-skip-fpscr',
             'restore-skip-mpu', 'restore-early-mutate', 'map-only', 'disabled')
    reports, inputs = {}, {}
    for case in cases:
        path = Path(str(args.prefix) + '-final-' + case + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        reports[case] = data
        inputs[str(path)] = sha(path)
    normal = reports['normal']
    expected_ns = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    expected_states = [(0, 0, 268, 6), (1, 16, 514, 7), (2, 0, 268, 8),
                       (3, 0, 270, 9), (4, 0, 268, 6)]
    states, counts = {}, {}
    for case, data in reports.items():
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[key] == normal[key]
        for path, digest in data['sourceBindings'].items():
            if path in normal['sourceBindings']:
                assert digest == normal['sourceBindings'][path]
        assert data['replacedClock'] == normal['replacedClock']
        for run in data['runs']:
            output = run['output']
            if data['control'] != 'normal':
                assert run['returncode'] and run['expectedFault'] in output
                continue
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', output)]
            assert measured == expected_ns
            restored = case in ('normal', 'translated')
            assert run['cpuRestored'] == restored
            assert run['mappingsFreed'] == run['graphFreed'] == run['backingFreed'] == (case != 'disabled')
            assert run['runtimeFreed'] == (case != 'disabled')
            assert run['checks'] == {'normal': 10602, 'translated': 10595,
                                     'map-only': 10279, 'disabled': 77}[case]
            counts.setdefault(case, {})[run['clock']] = run['checks']
            if restored:
                rows = re.findall(r'ARM core restore CPU: state=(\d+) exception=(\d+) pc=(\d+) cycles=(\d+) roundtrip=1 nativeLoads=0 clocks=unchanged', output)
                rows = [tuple(map(int, row)) for row in rows]
                assert rows == expected_states
                states[case + '/' + run['clock']] = rows
                assert 'ARM core CPU restore suite: states=5 rejected=45 nativeLoads=0 resumed=1' in output
    archive_path = Path(str(args.prefix) + '-source.zip')
    assert not archive_path.exists(), 'never overwrite frozen evidence'
    history, frozen = {}, {}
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
    result = dict(passed=True, inputs=inputs, history=history, mmioNs=expected_ns,
                  restoredStates=states, checks=counts, detectedControls=4,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='CPU leg only: bounded decoding before owned CPU/common/ARM writes, native full-archive byte roundtrips after deliberately mutating register/FPU/MPU state, five real execution boundaries including active IRQ and exception return, 45 unchanged-state refusals per clock, nativeLoads=0, debug-hit cleanup with point configuration retained, canceled allowance and unchanged full clock/raw icount. Real guest resumes through owned map/RCU/TCG teardown. Not aggregate CPU/controller/clock restore, past-epoch translation, services/board IRQ policy, public CPU backend, Core/descriptor integration, licensing or multi-engine speed acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM owned CPU restore campaign:', result['passed'], counts)


if __name__ == '__main__':
    main()
