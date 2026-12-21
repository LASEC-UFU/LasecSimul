"""Verify native-controller aggregate restore, epoch shifts and pending-IRQ exit.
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
    controls = ('state-skip-irq', 'state-skip-timer', 'state-skip-dwt',
                'state-allow-bound', 'state-allow-fraction', 'state-early-cpu',
                'state-allow-warp', 'state-ignore-hold', 'state-leave-irq')
    reports, inputs = {}, {}
    for case in ('normal', 'translated', *controls, 'cpu-only', 'disabled'):
        suffix = '-seventh' if case == 'normal' else '-final-' + case
        path = Path(str(args.prefix) + suffix + '.json')
        data = json.loads(path.read_text())
        assert data['passed'] and all(r['passed'] and not r['timedOut'] for r in data['runs'])
        assert [r['clock'] for r in data['runs']] == ['legacy', 'rational']
        reports[case] = data
        inputs[str(path)] = sha(path)
    normal = reports['normal']
    period = Fraction(10**9, 16000000)
    old_ns = [int(c * period) for c in (4, 5, 13, 14)]
    replay_ns = [int(c * period) for c in (4, 5, 15, 16)]
    assert 1375 + 125 == 1500 and 1375 + 750 == 2125
    counts, rows = {}, {}
    for case, data in reports.items():
        for key in ('baseIdentity', 'baseObjectsSha256', 'inventorySha256', 'originalCoreSourceSha256'):
            assert data[key] == normal[key]
        for path, digest in data['sourceBindings'].items():
            if path in normal['sourceBindings']:
                assert digest == normal['sourceBindings'][path]
        for run in data['runs']:
            output = run['output']
            if case in controls:
                assert run['returncode'] and run['expectedFault'] in output
                continue
            active = case in ('normal', 'translated')
            assert run['stateRestored'] == active
            assert run['cpuRestored'] == (case == 'cpu-only')
            assert run['graphFreed'] == run['backingFreed'] == run['runtimeFreed'] == (case != 'disabled')
            measured = [int(n) for n in re.findall(r'ARM core MMIO: phase=\d+ write=\d+ cycle=\d+ ns=(\d+)', output)]
            assert measured == (replay_ns if active else old_ns)
            expected = {'normal': {'legacy': 10418, 'rational': 10416},
                        'translated': {'legacy': 10411, 'rational': 10409},
                        'cpu-only': {'legacy': 10603, 'rational': 10603},
                        'disabled': {'legacy': 77, 'rational': 77}}
            assert run['checks'] == expected[case][run['clock']]
            counts.setdefault(case, {})[run['clock']] = run['checks']
            if active:
                required = ('sameEpoch=1 boundTimer=refused externalLevel=refused nativeLoads=0',
                            'fractionalOrigin=refused',
                            'epochShiftNs=125 timerExpiryNs=1500 dwtSinceNs=500 cycles=6 raw=preserved ram=preserved',
                            'afterReset=1 epochShiftNs=750 timerExpiryNs=2125',
                            'rejected=8 sameEpoch=1 pastEpoch=1 replayedIrq=1 timerFiredNs=2125 nativeLoads=0')
                for text in required:
                    assert text in output
                assert 'guest=17 mmio=4 irq=1 reset=1 retained=0' in output
                assert 'RCU callbacks drained and thread joined; pending=0' in output
                assert 'I/O cleanup and CPU owner detach synchronized' in output
                rows[case + '/' + run['clock']] = dict(mmioNs=measured, actualGuestInstructions=17,
                    originalTimerExpiryNs=1375, restoredExpiryNs=1500, postResetExpiryAndFireNs=2125,
                    dwtCountAfterOneMicrosecond=123 + 16)
    archive_path = Path(str(args.prefix) + '-source.zip')
    assert not archive_path.exists(), 'never overwrite frozen evidence'
    history, frozen = {}, {}
    with zipfile.ZipFile(archive_path, 'w', zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(args.prefix.parent.glob(args.prefix.name + '-*.json')):
            data = json.loads(path.read_text())
            history[str(path)] = dict(sha256=sha(path), passed=data.get('passed', False),
                                     metadataOnly=data.get('observationType') == 'timeout-metadata-only')
            if 'sourceBindings' not in data:
                continue
            dist = Path(data['linkCommand'][-1]).parent
            for source, digest in data['sourceBindings'].items():
                snapshot = dist / 'source-snapshot' / Path(source).name
                assert sha(snapshot) == digest
                target = path.stem + '/' + snapshot.name
                archive.write(snapshot, target)
                frozen[target] = digest
    result = dict(passed=True, inputs=inputs, history=history, nativeRestoreRows=rows, checks=counts,
                  detectedControls=len(controls), archive=str(archive_path), archiveSha256=sha(archive_path),
                  frozenSources=frozen, analyzerSha256=sha(Path(__file__)),
                  scope='Private M4F native-timer aggregate CPU/NVIC/SysTick/DWT/own-clock restore with owned preflight, exact-ns epochs, matching board levels and explicit pending-service refusal. Same-epoch byte roundtrip, +125 ns IRQ replay without dropping raw instructions/RAM, second +750 ns restore after power reset and actual SysTick firing at 2125 ns with DWT=139. Nested automatic-warp suspension and completed single-CPU frontier publication; low old NVIC CPU input before graph retirement and refuse open warp holds. Two clocks, nine controls and prior CPU/disabled paths. Not Core-bound/fractional-origin aggregate load, arbitrary services/event queues, public CPU backend, full Core/descriptor integration, licensing or speed acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('ARM native aggregate restore campaign:', result['passed'], counts)


if __name__ == '__main__':
    main()
