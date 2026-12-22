"""Independent USART wire geometry and nominal DMA grant/completion oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from fractions import Fraction
import re


def ceil(value):
    return (value.numerator + value.denominator - 1) // value.denominator


def line(output, name):
    return re.search('^' + name + '=(.*)$', output, re.M).group(1).strip().strip(',')


def next_hclk(at, cycles=1):
    tick = Fraction(at * 16000000, 1000000000)
    return ceil(Fraction((tick.numerator // tick.denominator + cycles) * 1000000000, 16000000))


def verify(run):
    mode, output = run['mode'], run['output']
    assert mode in ('direct', 'fifo', 'wide', 'alt', 'circular', 'double', 'wrong', 'badpar', 'mb4', 'mb8', 'mb4-circular', 'mb4-double')
    burst = 8 if mode == 'mb8' else 4 if mode.startswith('mb4') else 0
    circular, double = mode.endswith('circular'), mode.endswith('double')
    wide, negative = mode == 'wide', mode in ('wrong', 'badpar')
    rounds = 2 if circular or double else 1
    data2 = [0x155, 0xa6, 0x1ff, 0x100, 0x12, 0x1e3, 0x184, 0x27] if wide else [0x55, 0xa6, 0xff, 0, 0x12, 0xe3, 0x84, 0x27]
    data3 = [0x10f, 0x1e1, 0x3c, 0x1c3, 0x196, 0x169, 0x55, 0x1aa] if wide else [0x0f, 0xe1, 0x3c, 0xc3, 0x96, 0x69, 0x55, 0xaa]
    if circular:
        data2, data3 = data2[:4] * 2, data3[:4] * 2
    ram = list(map(int, line(output, 'serialDmaRam').split(',')))
    assert ram[:5] == [rounds, 0 if negative else rounds, 0 if mode == 'wrong' else rounds, rounds, 0 if negative else 0x5a]
    assert list(map(int, line(output, 'serialDmaData').split(','))) == data3 + ([0] * 8 if negative else data2)
    writes = [tuple(map(int, re.fullmatch(r'(\d+):(\d+):(\d+):(\d+)@(\d+)', item).groups())) for item in line(output, 'serialDmaWrites').split(',')]
    assert not any(kind == 2 and offset == 4 for kind, index, offset, value, at in writes)
    if burst:
        programs=[(offset,value) for kind,index,offset,value,at in writes if kind==3 and offset>=16 and (offset-16)%24==0 and value&1]
        assert len(programs)==4
        assert {offset for offset,value in programs}=={0x88,0x28,0xa0,0x58}
        for offset,value in programs:
            assert (value>>23)&3==(2 if burst==8 else 1)
            assert not value&((3<<21)|(3<<11)|(3<<13))
            assert bool(value&(1<<18))==double
            assert bool(value&(1<<8))==circular
        fifo=[value for kind,index,offset,value,at in writes if kind==3 and offset in (0x9c,0x3c,0xb4,0x6c)]
        assert fifo==[5 if burst==8 else 4]*4
    enables = {index: at for kind, index, offset, value, at in writes if kind == 2 and offset == 12 and value & 8192}
    assert set(enables) == {2, 3}
    bits, brr = (9, 17) if wide else (8, 16)
    frame_ticks = (bits + 2) * 4 * brr
    changes, first_ticks, serial_ends = {}, {}, {}
    for port, values in enumerate((data2, data3)):
        enabled = enables[2 + port]
        phase = Fraction(enabled * 64000000, 1000000000)
        first = phase.numerator // phase.denominator + frame_ticks
        first_ticks[port] = first
        changes.setdefault(enabled, []).append((port, 1))
        if port == 0 and negative:
            continue
        for frame, data in enumerate(values):
            levels = [0] + [(data >> bit) & 1 for bit in range(bits)] + [1]
            for slot, value in enumerate(levels):
                at = ceil(Fraction((first + frame * frame_ticks + slot * 4 * brr) * 1000000000, 64000000))
                changes.setdefault(at, []).append((port, value))
        serial_ends[port] = ceil(Fraction((first + 8 * frame_ticks) * 1000000000, 64000000))
    expected, mask = [], 0
    for at, updates in sorted(changes.items()):
        old = mask
        for port, value in updates:
            mask = (mask & ~(1 << port)) | (value << port)
        if mask != old:
            expected.append((mask, at))
    actual = [tuple(map(int, item.split('@'))) for item in line(output, 'serialDmaEdges').split(',')]
    assert actual == expected, (mode, next(((a, e) for a, e in zip(actual, expected) if a != e), (len(actual), len(expected))))
    irqs = [tuple(map(int, re.fullmatch(r'(\d+):(\d+)@(\d+)', item).groups())) for item in line(output, 'serialDmaIrqs').split(',')]
    expected_rises = []
    for port in range(2):
        tx_irq = 17 if port == 0 else 15 if mode == 'alt' else 14
        rx_irq = 12 if port == 0 else 16
        if port == 0 and negative:
            if mode == 'badpar':
                expected_rises.append((tx_irq, next_hclk(enables[2])))
            continue
        for block in range(rounds):
            count = (block + 1) * (4 if rounds == 2 else 8)
            tx_boundary = ceil(Fraction((first_ticks[port] + (count - 2) * frame_ticks) * 1000000000, 64000000))
            tx_at = next_hclk(tx_boundary)
            rx_sample = ceil(Fraction((first_ticks[port] + (count - 1) * frame_ticks + (bits * 4 + 6) * brr) * 1000000000, 64000000))
            rx_at = next_hclk(rx_sample, burst + 1 if burst else 3 if mode == 'fifo' else 2)
            assert tx_at < serial_ends[port]
            expected_rises.extend(((tx_irq, tx_at), (rx_irq, rx_at)))
    rises = sorted((line, at) for line, level, at in irqs if level)
    assert rises == sorted(expected_rises), (mode, rises, sorted(expected_rises))
    levels = {}
    for irq, high, at in irqs:
        assert high != levels.get(irq, 0)
        levels[irq] = high
    assert not any(levels.values()) and len(irqs) == 2 * len(expected_rises)
    return dict(data=data3 + ([0]*8 if negative else data2), edges=actual, irqs=irqs, txBeforeSerialTC=True, nominalDma=True)
