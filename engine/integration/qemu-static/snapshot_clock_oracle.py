"""Independent big-endian snapshot-v2 clock record oracle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import base64
import math
import struct


def decode(wire):
    assert len(wire) == 128
    mode, reserved, bias, reported = struct.unpack_from('>IIqq', wire)
    legacy = struct.unpack_from('>ddd', wire, 24)
    own = struct.unpack_from('>qQQQ', wire, 48)
    glob = struct.unpack_from('>qQQQ', wire, 80)
    assert not reserved and wire[112:] == bytes(16)
    if mode == 1:
        assert own == glob == (0, 0, 0, 0)
        assert all(math.isfinite(v) for v in legacy)
        assert 0 <= legacy[0] < 2**63 and 0 <= legacy[1] < 2**63 and legacy[2] > 0
        own_ns, global_ns = map(math.floor, legacy[:2])
    else:
        assert mode == 2 and wire[24:48] == bytes(24)
        for ps, phase, den, num in (own, glob):
            assert 0 <= ps < 2**63-1 and 0 <= phase < den <= num <= 10**15
        assert own[2:] == glob[2:]
        own_ns, global_ns = own[0]//1000, glob[0]//1000
    assert 0 <= own_ns+bias < 2**63 and global_ns+bias == reported and 0 <= reported < 2**63
    return dict(mode=mode, bias=bias, reported=reported, legacy=legacy, own=own, glob=glob)


def check(artifacts, clock):
    rows, errors = [], []
    try:
        assert len(artifacts) == 4
        for index, artifact in enumerate(artifacts):
            blob = base64.b64decode(artifact['contentBase64'], validate=True)
            assert struct.unpack_from('>I', blob, 8)[0] == 2
            assert struct.unpack_from('>I', blob, 16)[0] == 288
            row = decode(blob[160:288])
            assert row['reported'] == struct.unpack_from('>Q', blob, 24)[0]
            assert row['mode'] == (2 if clock == 'rational' else 1) and row['bias'] == 0
            own, glob = [125, 125, 250, 312.5][index], [125, 125, 187.5, 250][index]
            if row['mode'] == 1:
                assert row['legacy'] == (own, glob, 62500)
            else:
                assert row['own'] == (int(own*1000), 0, 1, 62500)
                assert row['glob'] == (int(glob*1000), 0, 1, 62500)
            rows.append(row)
    except (AssertionError, ValueError, struct.error) as error:
        errors.append(type(error).__name__)
    return dict(matched=not errors and len(rows) == 4, rows=rows, errors=errors)


def check_captures(wire_rows, clock_rows):
    rows, errors = [], []
    try:
        assert len(wire_rows) == len(clock_rows) == 4
        for phase, ((index, wire_hex), expected) in enumerate(zip(wire_rows, clock_rows)):
            assert int(index) == phase == expected[0]
            wire = bytes.fromhex(wire_hex)
            row = decode(wire)
            assert row['mode'] == expected[1] and row['bias'] == 0 and row['reported'] == expected[3]
            assert list(struct.unpack_from('>3Q', wire, 24)) == expected[4:7]
            assert list(row['own'][:2]) == expected[7:9]
            assert list(row['glob'][:2]) == expected[9:11]
            assert list(row['own'][2:]) == list(row['glob'][2:]) == expected[11:13][::-1]
            rows.append(row)
    except (AssertionError, ValueError, struct.error) as error:
        errors.append(type(error).__name__)
    return dict(matched=not errors and len(rows) == 4, rows=rows, errors=errors,
                records=[dict(phase=int(p), hex=h) for p, h in wire_rows])
