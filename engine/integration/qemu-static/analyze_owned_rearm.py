"""Validate the bounded owner timer-rearm experiment and its raw evidence."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--held-producer', action='store_true')
    args = parser.parse_args()
    root = args.output.parent
    inputs = {}

    def read(suffix):
        path = root / ('2026-12-20-irq-owner-rearm-' + suffix + '.json')
        inputs[str(path)] = hashlib.sha256(path.read_bytes()).hexdigest()
        return json.loads(path.read_text())

    perf, life = read('pinned-index'), read('native-life-campaign')
    assert perf['passed'] and perf['performanceRegressionResolved']
    assert life['passed']
    busy = [read('busy-valid-' + m) for m in ('owned', 'retained', 'native')]
    assert all(d['passed'] and len(d['rows']) == 64 for d in busy)
    assert busy[0]['rows'] == busy[1]['rows'] == busy[2]['rows']
    assert all(d['hashes'] == busy[0]['hashes'] for d in busy)
    assert '[LQEMU_OWNER_REARM] consumed=0' not in busy[0]['coreLog']
    assert '[LQEMU_OWNER_REARM] consumed=0' in busy[1]['coreLog']
    assert busy[0]['environment']['LASECSIMUL_LQEMU_RETAINED_REARM_EXIT'] == '0'
    assert busy[1]['environment']['LASECSIMUL_LQEMU_RETAINED_REARM_EXIT'] == '1'
    assert busy[2]['environment']['LASECSIMUL_LQEMU_OWNED_RUNNER'] == '0'
    components = {p: read('component-' + p) for p in
                  ('prepared', 'host-io', 'accounting', 'run', 'atomic', 'reset')}
    assert all(d['passed'] for d in components.values())
    oracle = read('steady-signals-oracle')
    assert oracle['passed'] and all(c['detected'] for c in oracle['controls'])
    for mode in (0, 1):
        signals = read('steady-signals-' + str(mode))
        assert signals['passed'] and signals['requestedFactors'] == [1, 1.5, 2, 2.5, 3, 0]
    held_cycles = 0
    if args.held_producer:
        build = read('gate-build')
        campaign = read('held-life-campaign')
        held = read('held-life-1')
        assert build['passed'] and build['exitGateProbe'] and campaign['passed']
        assert held['passed'] and held['expectExitGateProbe']
        assert build['ownSources'] == read('build')['ownSources'] | {
            k: v for k, v in build['ownSources'].items() if k.endswith('module-exit-gate-probe.inc')}
        for row in campaign['runs']:
            path = Path(row['report'])
            assert hashlib.sha256(path.read_bytes()).hexdigest() == row['reportSha256']
        events = [re.search(r'\] (pending|resumed|drained) owner=(\d+)', line).groups()
                  for line in held['exitGateLifecycle']]
        assert len(events) == 21 and len({owner for _, owner in events}) == 1
        assert [event for event, _ in events] == ['pending', 'resumed', 'drained'] * 7
        held_cycles = 7
    result = dict(passed=True, medianRates=perf['medianRates'],
                  ownedGainVsRetainedPercent=100 * (perf['ownedVsRetainedPipeline'] - 1),
                  busyDwtRowsExactlyEqual=64, heldProducerDrainCycles=held_cycles, inputs=inputs,
                  recordedFailedAssumptions=[
                      'Initial ARR=0 cases timed out in all three paths; model disables ARR=0. Other 56 cases matched exactly.',
                      'Initial signal trace used the wrong TRACE_FROM_NS variable and included active startup; halted-WFI oracle rejected it. Separate steady trace uses TIMER_TRACE_FROM_NS=700000000.'],
                  scope='Experimental opt-in STM32 IRQ100k regression gate passed on CPU4, three repetitions per path. Busy TIM2, component and six-factor signal checks passed; held-producer revalidation is recorded separately when requested. Not production promotion, all-device timing or global 3x capacity acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('OWNER_REARM validation:', result['passed'], result['medianRates'])


if __name__ == '__main__':
    main()
