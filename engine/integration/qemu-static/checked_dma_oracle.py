"""Independent nominal DMA beat-count oracle; not a silicon timing oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from fractions import Fraction
import re


def line(output, name):
    return re.search(r'^' + name + r'=(.*)$', output, re.M).group(1).strip().strip(',')


def ticks_at(at, rates):
    total = Fraction(0)
    for i, (start, hz) in enumerate(rates):
        end = min(at, rates[i + 1][0]) if i + 1 < len(rates) else at
        if end > start:
            total += Fraction((end - start) * hz, 1000000000)
        if end == at:
            return total
    raise AssertionError(at)


def tick_deadline(target, rates):
    total = Fraction(0)
    for i, (start, hz) in enumerate(rates):
        duration = Fraction((rates[i + 1][0] - start) * hz, 1000000000) if i + 1 < len(rates) else None
        if duration is None or target <= total + duration:
            due = start + (target - total) * 1000000000 / hz
            return (due.numerator + due.denominator - 1) // due.denominator
        total += duration
    raise AssertionError(target)


def verify(run):
    output, mode = run['output'], run['mode']
    assert mode == 'clock' or re.fullmatch(r'pack[0-2][0-2]', mode)
    p, m = (2, 1) if mode == 'clock' else (int(mode[4]), int(mode[5]))
    index, ps, ms = p * 3 + m, 1 << p, 1 << m
    stream = index % 8
    irq = 56 + stream if stream < 5 else 63 + stream
    ram = [int(v) for v in line(output, 'dmaRam').split(',')]
    data = [int(v) for v in line(output, 'dmaData').split(',')]
    assert ram == [1, 1, 7, 7, 0x5a]
    assert data == list(range(0x11223300, 0x11223310))
    programs = [tuple(map(int, record.split(':'))) for record in line(output, 'dmaPrograms').split(',')]
    events = [tuple(map(int, re.fullmatch(r'(\d+):(\d+)@(\d+)', record).groups())) for record in line(output, 'dmaIrqs').split(',')]
    clocks = [tuple(map(int, r.split(':'))) for r in line(output, 'dmaClocks').split(',') if r]
    assert len(clocks) == (2 if mode == 'clock' else 0)
    assert all(value == 0x80 for at, value in clocks)
    rates = [(0, 16000000)] + [(at, 8000000) for at, value in clocks]
    assert len(programs) == 2 and len(events) == 4
    assert [(n, level) for n, level, at in events] == [(irq, 1), (irq, 0)] * 2
    completions = []
    for number, (start, cr, count, source, destination, fcr) in enumerate(programs):
        assert cr == 0x695 | (p << 11) | (m << 13)
        assert count == 64 // ps and fcr == 0x24 | (index % 4)
        assert source == (0x20002000 if number else programs[0][3])
        if not number:
            assert 0x08000000 <= source < 0x08100000
        assert destination == (0x20002100 if number else 0x20001000)
        # Both ports alternate filling/draining for this one active stream.
        # Exactly count source beats and 64/MSIZE destination beats are needed.
        # The clock oscillator remains anchored to origin even before EN.
        cycles = count + 64 // ms
        elapsed = ticks_at(start, rates)
        due = tick_deadline(elapsed.numerator // elapsed.denominator + cycles, rates)
        rise, fall = events[2 * number], events[2 * number + 1]
        assert rise[2] == due, (mode, number, rise[2], due)
        assert rise[2] < fall[2] and (number == 0 or events[1][2] < start)
        if clocks:
            assert start < clocks[number][0] < due
        completions.append(due)
    return dict(programs=programs, events=events, clocks=clocks, completionsNs=completions, sourceWidth=ps, destinationWidth=ms, stream=stream, nominal=True)
