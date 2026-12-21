"""Verify terminal private-runtime TCG shutdown after I/O/owner/graph retirement.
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
    cases = ('normal', 'translated', 'runtime-skip-join', 'runtime-skip-code',
             'runtime-skip-contexts', 'graph-only', 'disabled')
    reports, inputs = {}, {}
    for case in cases:
        suffix = case + ('-v2' if case == 'runtime-skip-contexts' else '')
        path = Path(str(args.prefix) + '-final-' + suffix + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        reports[case] = data
        inputs[str(path)] = sha(path)
    normal = reports['normal']
    expected = [int(Fraction(c * 10**9, 16000000)) for c in (4, 5, 13, 14)]
    allocations = []
    for case, data in reports.items():
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[key] == normal[key]
        for path, digest in data['sourceBindings'].items():
            if path in normal['sourceBindings'] and Path(path).name != 'test_tcg_arm_core.py':
                assert digest == normal['sourceBindings'][path]
        for run in data['runs']:
            output = run['output']
            if data['control'] != 'normal':
                assert run['returncode'] and run['expectedFault'] in output
                continue
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', output)]
            assert measured == expected
            active = case in ('normal', 'translated')
            assert run['runtimeFreed'] == active
            assert run['graphFreed'] == run['backingFreed'] == (case != 'disabled')
            assert run['checks'] == {'normal': 10250, 'translated': 10243,
                                     'graph-only': 10229, 'disabled': 77}[case]
            if not active:
                assert 'TCG executable cache released' not in output
                continue
            ordered = ('CPU owner parked for I/O cleanup',
                       'TCG owner context detached',
                       'I/O cleanup and CPU owner detach synchronized',
                       'RCU recursive drain selftest callbacks=128',
                       'RCU callbacks drained and thread joined; pending=0',
                       'TCG executable cache released', 'TCG contexts released')
            positions = [output.index(text) for text in ordered]
            assert positions == sorted(positions)
            for text in ('RCU callbacks drained and thread joined; pending=0',
                         'TCG executable cache released', 'TCG contexts released'):
                assert output.count(text) == 1
            for text in ('TCG context shared-storage selftest passed',
                         'TCG context repeated cleanup selftest passed'):
                assert text in output
            match = re.search(r'codeBytes=(\d+) contextBytes=(\d+)', output)
            assert match and all(int(n) > 0 for n in match.groups())
            allocations.append(dict(case=case, clock=run['clock'],
                                    executableReservationBytes=int(match[1]),
                                    knownContextBytes=int(match[2])))
            if case == 'translated':
                blocks = re.findall(r'\[LQEMU_CORE_TB_RETIRE\] before=(\d+) after=(\d+)', output)
                assert len(blocks) == 1 and int(blocks[0][0]) > 0 and int(blocks[0][1]) == 0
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
                  releasedAllocations=allocations, detectedControls=3,
                  archive=str(archive_path), archiveSha256=sha(archive_path), frozenSources=frozen,
                  analyzerSha256=sha(Path(__file__)),
                  scope='Private single-owner bootstrap terminal shutdown: coordinated native protocol 2 I/O cleanup, actual owner return, private CPU/graph/backing retirement, foreign quiescent-reader refusal, actual callback-thread join, executable VirtualQuery MEM_FREE and observed context/pool/constraint frees. Two clocks, three controls and two older paths. Other runtime roots, arbitrary unload, restart, failed realization rollback, public backend, descriptor MCU and licensing/speed acceptance remain open.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM terminal TCG shutdown campaign:', result['passed'], allocations)


if __name__ == '__main__':
    main()
