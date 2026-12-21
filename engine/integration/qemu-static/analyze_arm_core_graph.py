"""Verify private ARM graph disposal, retained-view guards and caller RAM cleanup.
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
    suffixes = ('normal', 'translated', 'graph-ignore-core-pin', 'graph-ignore-clock-pin',
                'graph-keep-devices', 'graph-keep-container', 'cpu-only', 'disabled')
    reports, inputs = {}, {}
    for suffix in suffixes:
        path = Path(str(args.prefix) + '-final-' + suffix + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        reports[suffix] = data
        inputs[str(path)] = sha(path)
    normal = reports['normal']
    for data in reports.values():
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[key] == normal[key]
        if data['control'] != 'normal':
            assert all(r['returncode'] and r['expectedFault'] in r['output'] for r in data['runs'])
    expected = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    for suffix, checks in (('normal', 10229), ('translated', 10222), ('cpu-only', 10195), ('disabled', 77)):
        for run in reports[suffix]['runs']:
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', run['output'])]
            assert measured == expected and run['checks'] == checks
            assert run['graphFreed'] == run['backingFreed'] == (suffix in ('normal', 'translated'))
    for suffix in ('normal', 'translated'):
        for run in reports[suffix]['runs']:
            for text in ('type=armv7m-dwt ref=5 expected=1', 'type=clock ref=3 expected=2',
                         'type=irq ref=3 expected=2', 'type=memory-region ref=2 expected=1'):
                assert text in run['output']
    counts = []
    for run in reports['translated']['runs']:
        rows = re.findall(r'\[LQEMU_CORE_TB_RETIRE\] before=(\d+) after=(\d+)', run['output'])
        assert len(rows) == 1 and int(rows[0][0]) > 0 and int(rows[0][1]) == 0
        counts.append(dict(clock=run['clock'], before=int(rows[0][0]), after=0))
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
                  translatedBlocks=counts, detectedControls=4,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='Successful private Cortex-M4F bootstrap graph: retained real FlatView and external references refuse disposal; four embedded devices finalized; observed container/clock/IRQ heap frees and cleared slot. Caller RAM wrappers/blocks/preallocated buffers reclaimed after a held reader. Two clocks, four controls and two prior paths. Global runtime/TCG/JIT, failed realization rollback, restart and public backend are not accepted here.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM graph disposal campaign:', result['passed'], counts)


if __name__ == '__main__':
    main()
