"""Independent joined snapshot/IRQ oracle; never invokes native state loaders.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import base64
import hashlib
import re
import struct
from snapshot_cpu_oracle import _row as cpu_row
from clock_restore_oracle import translated


def grouping(blob):
    at = 288
    for _ in range(2):
        at += 16+struct.unpack_from('>I', blob, at+8)[0]
    return struct.unpack_from('>I', blob, at+16+3072)[0]


def row(blob, index):
    cpu = cpu_row(blob, index)
    at, sections = 288, []
    for _ in range(5):
        size = struct.unpack_from('>I', blob, at+8)[0]
        sections.append(blob[at+16:at+16+size])
        at += 16+size
    nvic = sections[2]
    count = struct.unpack_from('>I', blob, 52)[0]
    group = struct.unpack_from('>I', nvic, 3072)[0]
    vectors = [struct.unpack_from('>hBBBB', nvic, i*6) for i in range(count)]
    eligible = [(v[0], i) for i, v in enumerate(vectors) if i and v[1] and v[2]]
    raw_pending, pending = min(eligible, default=(256, 0))
    active = [v[0] for v in vectors if v[3]]
    raw_active = min(active, default=256)
    def grouped(p): return p if p < 0 else p & ~((1 << (group+1))-1)
    pending_prio, active_prio = grouped(raw_pending), grouped(raw_active)
    execution = min(active_prio, grouped(cpu[13]) if cpu[13] else 256,
                    0 if cpu[11] else 256, -1 if cpu[12] else 256)
    exception = cpu[6]
    service = 0 if exception == -1 else 3 if exception == 16 else 4 if exception == 0x10005 else 2 if exception >= 0x10000 else 1
    ipsr = cpu[5]
    return [index, pending, pending_prio, active_prio, execution, len(active),
            int(pending_prio < active_prio), int(pending_prio < execution),
            int(bool(ipsr and vectors[ipsr][3])), service, cpu[7]&0x4a0,
            struct.unpack_from('>Q', blob, 24)[0]]


def check(artifacts, directory, output):
    variants = [dict(index=int(p.stem.split('-')[-1]), path=str(p), size=p.stat().st_size,
                     sha256=hashlib.sha256(p.read_bytes()).hexdigest(),
                     contentBase64=base64.b64encode(p.read_bytes()).decode())
                for p in sorted(directory.glob('joined-*.bin'))]
    parsed = [list(map(int, r)) for r in re.findall(
        r'TCG joined row: index=(\d+) pending=(\d+) pending_prio=(-?\d+) active_prio=(-?\d+) exec_prio=(-?\d+) active=(\d+) line=(\d+) take=(\d+) ipsr_active=(\d+) service=(\d+) requests=(\d+) saved=(\d+) shift=(\d+)', output)]
    clocks = re.findall(r'TCG joined clock row: index=(\d+) saved=([0-9a-f]{256}) target=([0-9a-f]{256})', output)
    expected, errors = [], []
    try:
        blobs = {a['index']: base64.b64decode(a['contentBase64'], validate=True) for a in artifacts+variants}
        assert len(artifacts) == 4 and len(variants) == 16 and len(parsed) == len(clocks) == 21
        assert set(blobs) == {0, 1, 2, 3, 10, 11, 12, 13, 20, 21, 22, 23, *range(30, 38)}
        for actual in parsed:
            index = actual[0]
            original = blobs[0 if index == 4 else index]
            current = blobs[2] if index == 4 else blobs[index] if index < 4 else blobs[1 if index >= 30 else 0]
            shift = struct.unpack_from('>Q', current, 24)[0]-struct.unpack_from('>Q', original, 24)[0]
            expected.append(row(original, index)+[shift])
            assert actual == expected[-1], ('joined', index)
        for index_text, saved, target in clocks:
            index = int(index_text)
            original = blobs[0 if index == 4 else index]
            current = blobs[2] if index == 4 else blobs[index] if index < 4 else blobs[1 if index >= 30 else 0]
            assert bytes.fromhex(saved) == original[160:288]
            status, planned = translated(original[160:288], current[160:288])
            assert status == 0 and bytes.fromhex(target) == planned, ('clock', index)
        by_id = {r[0]: r for r in parsed}
        assert by_id[10][5] == 1 and by_id[11][5] == 2
        assert by_id[12][5] == 1 and by_id[12][8] == 0
        assert by_id[13][5] == by_id[13][8] == 0
        assert by_id[1][6:8] == [1, 0]  # asserted line even while masked
        assert by_id[21][9] == 3 and by_id[23][10] == 0x4a0
        assert [grouping(blobs[i]) for i in range(30,38)] == list(range(8))
    except (AssertionError, ValueError, KeyError, struct.error) as error:
        errors.append(str(error) or type(error).__name__)
    return dict(matched=not errors and len(expected) == 21, rows=parsed, expected=expected,
                errors=errors, variants=variants, scope='joined decoded fields, native priority/line/eligibility and clock plan; not state application or complete resume policy')
