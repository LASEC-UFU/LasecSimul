"""Verify owned mappings on a private ARM core through execution and retirement.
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
    cases = ('normal-v2', 'translated', 'no-runtime', 'map-ignore-binding',
             'map-early-completion', 'map-no-receipt', 'runtime-only', 'disabled')
    reports, inputs = {}, {}
    for case in cases:
        path = Path(str(args.prefix) + '-final-' + case + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        reports[case] = data
        inputs[str(path)] = sha(path)
    normal = reports['normal-v2']
    expected = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    counts = {}
    for case, data in reports.items():
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[key] == normal[key]
        for path, digest in data['sourceBindings'].items():
            if path in normal['sourceBindings'] and Path(path).name != 'test_tcg_arm_core.py':
                assert digest == normal['sourceBindings'][path]
        assert data['replacedArmTlb'] == normal['replacedArmTlb']
        for run in data['runs']:
            output = run['output']
            if data['control'] != 'normal':
                assert run['returncode'] and run['expectedFault'] in output
                continue
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', output)]
            assert measured == expected
            mapped = case in ('normal-v2', 'translated', 'no-runtime')
            assert run['mappingsFreed'] == mapped
            assert run['graphFreed'] == run['backingFreed'] == (case != 'disabled')
            assert run['runtimeFreed'] == (case in ('normal-v2', 'translated', 'runtime-only'))
            assert run['checks'] == {'normal-v2': 10279, 'translated': 10272,
                                     'no-runtime': 10258, 'runtime-only': 10250,
                                     'disabled': 77}[case]
            counts.setdefault(case, {})[run['clock']] = run['checks']
            if case == 'translated':
                rows = re.findall(r'\[LQEMU_CORE_TB_RETIRE\] before=(\d+) after=(\d+)', output)
                assert len(rows) == 1 and int(rows[0][1]) == 0
                # Map destruction may have flushed live TBs before CPU retirement.
            if run['runtimeFreed']:
                assert 'RCU callbacks drained and thread joined; pending=0' in output
                assert 'TCG context shared-storage selftest passed' in output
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
    result = dict(passed=True, inputs=inputs, history=history, mmioNs=expected,
                  checks=counts, detectedControls=3,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='Owned flash/RAM/MMIO mappings on private Cortex-M4F AS, real reset/Thumb/IRQ and timestamp oracle, overlap/PPB refusal, tracked retirement after a retained FlatView and external RAM-region QOM pin, observed three metadata/two RAMBlock/two caller-buffer frees, registered-empty-map quiescence refusal. Two clocks, three controls, standalone graph path and prior runtime/disabled paths. Not a public CPU table, full Core/descriptor integration, restart/rollback, licensing or multi-engine speed acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM owned map integration campaign:', result['passed'], counts)


if __name__ == '__main__':
    main()
