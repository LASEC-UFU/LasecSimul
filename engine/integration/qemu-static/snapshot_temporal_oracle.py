"""Independent exact timer-origin and causal timestamp oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import base64
from fractions import Fraction
import hashlib
import re
import struct
from snapshot_clock_oracle import decode
from clock_restore_oracle import translated
from snapshot_controller_oracle import _clock


def raw_ns(s, field):
    if s['mode'] == 1:
        return Fraction(s['legacy'][0 if field == 'own' else 1])
    ps, phase, den, _ = s[field]
    return (ps+Fraction(phase, den))/1000


def row(blob, current_blob, index):
    saved, current = decode(blob[160:288]), decode(current_blob[160:288])
    status, target_wire = translated(blob[160:288], current_blob[160:288])
    assert status == 0
    target = decode(target_wire)
    at, sections = 288, []
    for _ in range(5):
        size = struct.unpack_from('>I', blob, at+8)[0]
        sections.append(blob[at+16:at+16+size]);at += size+16
    systick, dwt = sections[3:]
    _, at = _clock(systick, 0);_, at = _clock(systick, at)
    ctrl, unused, active, limit, delta, frac, period, last, next_event, expiry = struct.unpack_from('>IqBQQIqqqq', systick, at)
    _, at = _clock(dwt, 0)
    since = struct.unpack_from('>q', dwt, at+12)[0]
    frontier = lambda s: max(s['reported'], int(raw_ns(s, 'own'))+s['bias'])
    assert last <= frontier(saved) and since <= frontier(saved)
    interval = next_event-last
    p = Fraction(period)+Fraction(frac, 2**32)
    if active: assert interval in (int(max(delta, 1)*p), int((delta+1)*p))
    sf = raw_ns(saved, 'glob') % 1
    cf = raw_ns(current, 'glob') % 1
    assert Fraction(current['reported'])+cf >= Fraction(saved['reported'])+sf
    due, edge = False, -1
    if active:
        assert expiry == next_event
        due = expiry <= saved['reported']
        point = raw_ns(current, 'glob')
        if not due: point += expiry-saved['reported']-sf
        ps = point*1000
        edge = -(-ps.numerator//ps.denominator)
        assert 0 <= edge < 2**63-1
    return [index, frontier(saved), frontier(target), interval, active, int(sf == cf), edge, int(due)]


def check(artifacts, directory, output):
    variants = [dict(index=int(p.stem.split('-')[-1]), path=str(p), size=p.stat().st_size,
                     sha256=hashlib.sha256(p.read_bytes()).hexdigest(), contentBase64=base64.b64encode(p.read_bytes()).decode())
                for p in sorted(directory.glob('temporal-*.bin'))]
    rows = [list(map(int, r)) for r in re.findall(
        r'TCG temporal row: index=(\d+) saved_frontier=(\d+) target_frontier=(\d+) interval=(\d+) active=(\d+) exact_ns=(\d+) edge_ps=(-?\d+) due=(\d+)', output)]
    expected, errors = [], []
    try:
        blobs = {a['index']: base64.b64decode(a['contentBase64'], validate=True) for a in artifacts+variants}
        assert len(artifacts) == 4 and len(variants) == 5 and len(rows) == 10
        for actual in rows:
            index = actual[0]
            source = blobs[1] if index == 4 else blobs[index]
            current = blobs[2] if index in (4,50) else blobs[index] if index < 4 else blobs[1]
            expected.append(row(source, current, index));assert expected[-1] == actual, ('temporal', index)
        by_id = {r[0]: r for r in rows}
        assert by_id[4][5:7] == [0, 249500]
        assert by_id[50][1] == 250 and by_id[54][-1] == 1
        assert by_id[51][4] == by_id[52][4] == 1 and by_id[53][4] == 0
    except (AssertionError, ValueError, KeyError, struct.error) as error:
        errors.append(str(error) or type(error).__name__)
    return dict(matched=not errors and len(expected) == 10, rows=rows, expected=expected,
                errors=errors, variants=variants, scope='causality, native interval shapes and Core-ps scheduling plan; synthetic variants explicitly mutated, no event enqueue or complete timer load')
