"""Explain WFI quantization using exact fractions and measured pin timestamps.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
from fractions import Fraction as F
import hashlib
import json
from pathlib import Path
import re

sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def analyze(report, owned):
    def require(ok, message):
        if not ok:
            raise ValueError(message)

    def rows(tag):
        return [{k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}
                for line in report['coreLog'].splitlines() if tag in line]

    ticks, clocks = rows('[LQEMU_TIMER]'), rows('[LQEMU_CLOCK_TRACE]')
    require(len(ticks) == len(clocks) == 48, '48 paired tick/clock observations required')
    origin = F(clocks[0]['own']) + F(clocks[0]['phase'], clocks[0]['hz'])
    period = F(clocks[0]['num'], clocks[0]['hz'])
    timer_intervals = set()
    for i, (tick, clock) in enumerate(zip(ticks, clocks)):
        require(clock['status'] == 0 and clock['halted'] == 1, 'owner snapshot must be valid and halted')
        require(tick['bound'] == int(owned), 'timer ownership differs')
        require(F(clock['num'], clock['hz']) == period, 'CPU period changed in trace')
        own = F(clock['own']) + F(clock['phase'], clock['hz'])
        require(((own - origin) / period).denominator == 1, 'clock phase changed outside whole cycles')
        duration = (F(tick['period']) + F(tick['frac'], 1 << 32)) * (tick['limit'] + 1)
        timer_interval = duration.numerator // duration.denominator
        timer_intervals.add(timer_interval)
        require(tick['next'] - tick['last'] == timer_interval, 'ptimer fixed-point interval differs')
        require(tick['now'] == tick['last'], 'callback virtual ns differs from expiration')
        if i:
            require(tick['last'] - ticks[i-1]['last'] == timer_interval, 'steady timer sequence changed')
        if owned:
            require(clock['bias'] == clocks[0]['bias'], 'owned WFI changed bias')
            raw_deadline = (tick['last'] - clock['bias']) * 1000
            require(tick['queue'] == raw_deadline == clock['global'] and clock['globalPhase'] == 0,
                    'Core/global publication differs from timer deadline')
            quotient = (raw_deadline - origin) / period
            cycles = -(-quotient.numerator // quotient.denominator)
            require(own == origin + cycles * period, 'WFI must land on first CPU cycle reaching deadline')
            require(0 <= own - raw_deadline < period, 'WFI overshoot exceeds one CPU cycle')
        elif i:
            require(clock['bias'] > clocks[i-1]['bias'], 'native WFI warp did not advance bias')

    pin_count, interval_count = 0, 0
    measured_intervals = set()
    for run in report['runs']:
        intervals = []
        for window in run['measured']['systick']['windows']:
            for edge in window:
                pin_count += 1
                if owned:
                    # A GPIO write at a CPU cycle is projected down to integer ns.
                    # Find the first cycle not before this sample's 1 ns bin.
                    q = (edge['t'] * 1000 - clocks[0]['bias'] * 1000 - origin) / period
                    cycles = -(-q.numerator // q.denominator)
                    projected = (origin + cycles * period + clocks[0]['bias'] * 1000) // 1000
                    require(projected == edge['t'], 'pin phase is not on the conserved CPU cycle grid')
            intervals += [b['t'] - a['t'] for a, b in zip(window, window[1:])]
        require(intervals == run['measured']['systick']['intervalsNs'], 'stored intervals differ from pin windows')
        require(sorted(intervals)[len(intervals)//2] == run['measured']['systick']['medianNs'],
                'stored median differs from pin windows')
        interval_count += len(intervals)
        measured_intervals.update(intervals)
    require(pin_count > 0 and interval_count > 0, 'raw pin observations missing')
    return dict(ticks=len(ticks), pins=pin_count, pinIntervals=interval_count,
                cpuPeriodPs=str(period), timerIntervalsNs=sorted(timer_intervals),
                measuredPinIntervalsNs=sorted(measured_intervals),
                biasFirstNs=clocks[0]['bias'], biasLastNs=clocks[-1]['bias'],
                firstCycleAndPinGridVerified=owned)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--index', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    index = json.loads(args.index.read_text())
    reports, results = [], []
    for record in index['runs']:
        path = Path(record['report'])
        if record['returncode'] or sha(path) != record['sha256']:
            raise ValueError('runtime observation failed or changed')
        report = json.loads(path.read_text())
        if not report['passed']:
            raise ValueError('functional runtime failed')
        reports.append(report)
        results.append(analyze(report, record['mode'] == 1))
    if len(reports) != 2 or [r['mode'] for r in index['runs']] != [0, 1]:
        raise ValueError('disabled/enabled ordered pair required')
    controls = []
    bad = copy.deepcopy(reports[1])
    bad['runs'][0]['measured']['systick']['windows'][0][0]['t'] += 2
    try:
        analyze(bad, True)
    except ValueError as error:
        controls.append(dict(control='pin-plus-2ns', detected='pin phase' in str(error), error=str(error)))
    else:
        controls.append(dict(control='pin-plus-2ns', detected=False))
    bad = copy.deepcopy(reports[1])
    lines = bad['coreLog'].splitlines()
    i = next(i for i, line in enumerate(lines) if '[LQEMU_CLOCK_TRACE]' in line)
    lines[i] = re.sub(r' phase=(\d+)', lambda m: ' phase=' + str(int(m[1]) + 1), lines[i], count=1)
    bad['coreLog'] = '\n'.join(lines)
    try:
        analyze(bad, True)
    except ValueError as error:
        controls.append(dict(control='clock-plus-one-phase-unit', detected=True, error=str(error)))
    else:
        controls.append(dict(control='clock-plus-one-phase-unit', detected=False))
    result = dict(passed=all(c['detected'] for c in controls), results=results, controls=controls,
                  indexSha256=sha(args.index), analyzerSha256=sha(Path(__file__)),
                  scope='Measured difference: native bias warp versus conserved CPU cycle phase during WFI. '
                        'Fraction oracle validates 48 owned wake boundaries and raw pin phase grid. '
                        'Does not establish native trace equality, whole-system speed, physical cycle accuracy or production acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('WFI phase oracle:', result['passed'], results)
    return 0 if result['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
