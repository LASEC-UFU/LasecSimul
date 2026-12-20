"""Exact Fraction oracle, independent of the native clock translation code.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import errno
from fractions import Fraction
import re
import struct
from snapshot_clock_oracle import decode


def translated(saved_wire, current_wire):
    saved, current = decode(saved_wire), decode(current_wire)
    assert saved['mode'] == current['mode']
    result = bytearray(current_wire)
    if saved['reported'] > current['reported']:
        return -errno.ERANGE, None
    if saved['mode'] == 1:
        own, old_global = map(Fraction, saved['legacy'][:2])
        target = Fraction(current['legacy'][1]) + own - old_global
        if target < 0:
            return -errno.ERANGE, None
        rounded = float(target)
        if rounded >= 2**63 or not 0 <= int(rounded)+current['bias'] < 2**63:
            return -errno.ERANGE, None
        struct.pack_into('>d', result, 24, rounded)
    else:
        own = Fraction(saved['own'][0]) + Fraction(saved['own'][1], saved['own'][2])
        old = Fraction(saved['glob'][0]) + Fraction(saved['glob'][1], saved['glob'][2])
        now = Fraction(current['glob'][0]) + Fraction(current['glob'][1], current['glob'][2])
        target = now + own - old
        if not 0 <= target < 2**63-1:
            return -errno.ERANGE, None
        ps = target.numerator//target.denominator
        phase = (target-ps)*current['own'][2]
        assert phase.denominator == 1
        if not 0 <= ps//1000+current['bias'] < 2**63:
            return -errno.ERANGE, None
        struct.pack_into('>qQ', result, 48, ps, phase.numerator)
    decode(result)
    return 0, bytes(result)


def check(output):
    errors, count, failures = [], 0, 0
    rows = re.findall(r'TCG clock translate row: case=(\d+) status=(-?\d+) saved=([0-9a-f]{256}) current=([0-9a-f]{256}) result=([0-9a-f]{256}|-)', output)
    restores = re.findall(r'TCG clock restore row: phase=(\d+) expected=([0-9a-f]{256}) original=([0-9a-f]{256})', output)
    past = re.findall(r'TCG clock restore past: phase=(\d+) saved=([0-9a-f]{256}) current=([0-9a-f]{256}) result=([0-9a-f]{256})', output)
    try:
        assert len(rows) == 139
        for index, (case, status, saved, current, result) in enumerate(rows):
            assert int(case) == index
            expected_status, expected_wire = translated(bytes.fromhex(saved), bytes.fromhex(current))
            assert int(status) == expected_status, ('status', case, status, expected_status)
            assert (bytes.fromhex(result) if result != '-' else None) == expected_wire, ('result', case)
            count += 1
            failures += expected_status != 0
        assert len(restores) == 4
        for phase, (actual_phase, expected, original_hex) in enumerate(restores):
            assert int(actual_phase) == phase
            original = bytes.fromhex(original_hex)
            s = decode(original)
            saved = bytearray(original)
            if s['mode'] == 1:
                struct.pack_into('>d', saved, 24, s['legacy'][0]+17.25)
            else:
                ps, p, d, _ = s['own']
                ps += 17000+(p+1)//d
                p = (p+1)%d
                struct.pack_into('>qQ', saved, 48, ps, p)
            expected_status, expected_wire = translated(saved, original)
            assert expected_status == 0 and bytes.fromhex(expected) == expected_wire
        assert len(past) == 2
        for phase, saved, current, result in past:
            assert int(phase) in (2, 3)
            status, expected = translated(bytes.fromhex(saved), bytes.fromhex(current))
            assert status == 0 and bytes.fromhex(result) == expected
    except (AssertionError, ValueError, OverflowError, struct.error) as error:
        errors.append(str(error) or type(error).__name__)
    return dict(matched=not errors and count == 139, vectorCount=count,
                expectedRangeRefusals=failures, nativeRestorePhases=len(restores),
                realPastClockRestores=len(past), errors=errors)
