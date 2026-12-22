"""Independent frame geometry in exact PCLK fractions for the Core loopback.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from fractions import Fraction as F


def normalized(run):
    result = {}
    for label in ('Writes', 'Reads', 'Clocks', 'Edges', 'Irqs'):
        line = re.search('^usart' + label + '=(.*)$', run['output'], re.M).group(1).strip()
        result[label] = [tuple(map(int, value.split(':'))) + (int(at) - run['origin'],)
                         for value, at in (item.split('@') for item in line.split(',') if item)]
    result['Ram'] = [int(v) for v in re.search('^usartRam=(.*)$', run['output'], re.M).group(1).strip().strip(',').split(',')]
    return result


def verify(trace, mode):
    clocks = trace['Clocks']
    assert clocks[0] == (16000000, 0, 0, 0)
    assert clocks[-1][:3] == (16000000, 0x1400, 0x20003)

    def rate(row):
        hz, cfgr, _, _ = row
        assert hz == 16000000 and not (cfgr & 0x3ff)
        return F(hz * 4, (1, 1, 1, 1, 2, 4, 8, 16)[(cfgr >> 10) & 7])

    segments, phase = [], F(0)
    for i, row in enumerate(clocks):
        start, end = row[-1], clocks[i+1][-1] if i+1 < len(clocks) else 10**12
        segments.append((start, end, phase, rate(row)))
        phase += F(end-start, 10**9) * rate(row)

    def ticks(at):
        for start, end, phase, hz in segments:
            if start <= at < end:
                return phase + F(at-start, 10**9) * hz
        raise AssertionError(at)

    def deadline(target):
        for start, end, phase, hz in segments:
            at = F(start) + (target-phase)*10**9/hz
            if start <= at <= end:
                return -(-at.numerator//at.denominator)
        raise AssertionError(target)

    expected, receive, words = [], [], []
    level = False
    brr = cr = stop = 0
    pending = active = next_tick = None
    position = completed = 0

    def set_level(high, at):
        nonlocal level
        if high != level:
            expected.append((int(high), at))
            level = high

    def config():
        units = ((brr >> 4)*8 + (brr & 7)) if cr & 0x8000 else brr
        word = 9 if cr & 0x1000 else 8
        parity = bool(cr & 0x400)
        return units, word, parity, (2, 1, 4, 3)[stop >> 12]

    def frame(data, origin, at):
        nonlocal active, position, next_tick
        units, word, parity, stop_half = config()
        width = word-int(parity)
        data &= (1 << width)-1
        bits = [0] + [(data >> i) & 1 for i in range(width)]
        if parity:
            p = int(bool(cr & 0x200))
            for bit in bits[1:]:
                p ^= bit
            bits.append(p)
        active = [(bool(bit), units*4) for bit in bits] + [(True, units*stop_half*2)]
        position = 0
        set_level(False, at)
        next_tick = origin + active[0][1]
        receive.append(deadline(origin + units*((word+1)*4+(1 if stop_half == 1 else 2))))
        words.append(data)

    def advance(at):
        nonlocal active, pending, next_tick, position, completed
        while next_tick is not None and deadline(next_tick) <= at:
            origin, when = next_tick, deadline(next_tick)
            if active is not None:
                position += 1
                if position < len(active):
                    set_level(active[position][0], when)
                    next_tick += active[position][1]
                    continue
                completed += 1
            active = next_tick = None
            if pending is not None:
                data, pending = pending, None
                frame(data, origin, when)

    for kind, index, reg, value, at in trace['Writes']:
        if kind != 2:
            continue
        assert index == 2
        advance(at)
        if reg == 8:
            brr = value
        elif reg == 16:
            stop = value
        elif reg == 12:
            assert cr == 0 and value & 0x202c == 0x202c
            cr = value
            units, word, _, stop_half = config()
            next_tick = int(ticks(at)) + units*((word+1)*4+stop_half*2)
            set_level(True, at)
        elif reg == 4:
            assert pending is None
            if next_tick is None:
                frame(value, int(ticks(at)), at)
            else:
                pending = value
        else:
            raise AssertionError((reg, value))
    advance(200000)
    assert completed == 3 and pending is None and next_tick is None
    assert len(trace['Edges']) == len(expected), (mode, expected, trace['Edges'])
    for (want, when), (actual, at) in zip(expected, trace['Edges']):
        assert actual == want and when <= at <= when+1, (mode, (want, when), (actual, at))
    rises = [at for line, high, at in trace['Irqs'] if high]
    assert len(rises) == len(receive) == trace['Ram'][0] == 3
    assert all(0 <= at-wanted <= 63 for wanted, at in zip(receive, rises)), (receive, rises)
    data_reads = [(value, at) for index, reg, value, at in trace['Reads'] if reg == 4]
    assert [value for value, _ in data_reads] == words
    assert all(at >= when for (_, at), when in zip(data_reads, receive))
    assert [trace['Ram'][9+2*i] for i in range(3)] == words
    assert all(trace['Ram'][8+2*i] & 47 == 32 for i in range(3))
    assert trace['Ram'][4] == 0x5a and trace['Ram'][6] == 0x55
    return dict(expectedEdges=expected, receiveDeadlines=receive, words=words, completed=completed,
                readChecks=len(data_reads), granularityNs=1, irqToleranceNs=63,
                receiver='nominal center sample; no majority/noise or silicon latency equivalence')
