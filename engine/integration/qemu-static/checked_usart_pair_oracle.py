"""Two independent UART frame-geometry proofs plus the cross-wire reply relation.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import re
from checked_usart_oracle import verify as verify_uart


def normalized(run):
    result = {}
    for label in ('Writes', 'Reads', 'Clocks', 'Edges', 'Irqs'):
        line = re.search('^pair' + label + '=(.*)$', run['output'], re.M).group(1).strip()
        result[label] = [tuple(map(int, value.split(':'))) + (int(at)-run['origin'],)
                         for value, at in (item.split('@') for item in line.split(',') if item)]
    result['Ram'] = [int(v) for v in re.search('^pairRam=(.*)$', run['output'], re.M).group(1).strip().strip(',').split(',')]
    return result


def verify(trace, mode):
    assert trace['Ram'][0] == trace['Ram'][1] == 3
    assert all(gate in (0, 0x60003) for _, _, gate, _ in trace['Clocks'])
    gpio = {(index, reg): (value, at) for kind, index, reg, value, at in trace['Writes'] if kind == 0}
    assert gpio[0, 0][0] == 0xa0 and gpio[0, 32][0] == 0x7700
    assert gpio[1, 0][0] == 0xa00000 and gpio[1, 36][0] == 0x7700
    proofs = {}
    for source, target, bit, irq, ram_base in ((2, 3, 0, 39, 16), (3, 2, 1, 38, 8)):
        # Isolate a physical direction; do not infer received data from a
        # model shortcut. The existing independent geometry checks the TX
        # bits against that wire and the opposite peripheral's DR/IRQ/SRAM.
        view = dict(Writes=[(kind, 2, reg, value, at) for kind, index, reg, value, at in trace['Writes'] if kind == 2 and index == source],
                    Reads=[(2, reg, value, at) for index, reg, value, at in trace['Reads'] if index == target],
                    Clocks=[(hz, cfgr, gate & ~0x40000, at) for hz, cfgr, gate, at in trace['Clocks']],
                    Irqs=[row for row in trace['Irqs'] if row[0] == irq], Edges=[], Ram=trace['Ram'].copy())
        previous = False
        for mask, at in trace['Edges']:
            high = bool(mask & (1 << bit))
            if high != previous:
                view['Edges'].append((int(high), at))
                previous = high
        view['Ram'][0] = trace['Ram'][target-2]
        view['Ram'][8:14] = trace['Ram'][ram_base:ram_base+6]
        proofs[str(source) + '-to-' + str(target)] = verify_uart(view, mode)
    received = [(value, at) for index, reg, value, at in trace['Reads'] if index == 3 and reg == 4]
    replies = [(value, at) for kind, index, reg, value, at in trace['Writes'] if kind == 2 and index == 3 and reg == 4]
    assert len(received) == len(replies) == 3
    assert all(reply == (data ^ 0x5a) and sent_at >= read_at for (data, read_at), (reply, sent_at) in zip(received, replies))
    return dict(directions=proofs, irqLines=[38, 39], replyXor=90, fullDuplex=True, granularityNs=1)
