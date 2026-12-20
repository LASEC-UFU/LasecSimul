"""Independent reader for fixture-generated native controller payloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import base64
import hashlib
import struct


def _clock(data, at):
    period = struct.unpack_from('>Q', data, at)[0]
    at += 8
    multiplier, divider = 1, 1
    if data[at:at+14] == b'\x05\x0cclock/muldiv':
        version, multiplier, divider = struct.unpack_from('>III', data, at+14)
        assert version == 1
        at += 26
    return (period, multiplier, divider), at


def _row(blob, index, shift):
    at, sections = 160, []
    for tag, version in enumerate([1, 22, 4, 3, 1], 1):
        actual, v, size, reserved = struct.unpack_from('>IIII', blob, at)
        assert actual == tag and v == version and not reserved
        sections.append(blob[at+16:at+16+size])
        at += 16 + size
    assert at == len(blob)
    nvic, systick, dwt = sections[2:]
    assert len(nvic) == 3077 and not nvic[-1]
    group = struct.unpack_from('>I', nvic, 3072)[0]
    ref_clock, at = _clock(systick, 0)
    cpu_clock, at = _clock(systick, at)
    control, legacy, enabled, limit, delta, frac, period, last, next_event, expiry = struct.unpack_from('>IqBQQIqqqq', systick, at)
    at += struct.calcsize('>IqBQQIqqqq')
    assert systick[at:] == b'\0' and not legacy
    dwt_clock, at = _clock(dwt, 0)
    ctrl, demcr, count, since = struct.unpack_from('>IIIq', dwt, at)
    at += struct.calcsize('>IIIq')
    assert dwt[at:] == b'\0'
    return [index, shift, enabled, last+shift, next_event+shift,
            expiry+shift if expiry != -1 else -1, since+shift, count, limit,
            period, frac, group, cpu_clock[1], cpu_clock[2], dwt_clock[1], dwt_clock[2]]


def check(artifacts, variant_path, rows):
    variant, expected, errors = None, [], []
    if variant_path.exists():
        data = variant_path.read_bytes()
        variant = dict(path=str(variant_path), size=len(data),
                       sha256=hashlib.sha256(data).hexdigest(),
                       contentBase64=base64.b64encode(data).decode())
    try:
        assert len(artifacts) == 4 and variant is not None
        blobs = [base64.b64decode(a['contentBase64'], validate=True) for a in artifacts]
        for index, blob in enumerate(blobs):
            expected.append(_row(blob, index, 0))
            if index == 1:
                expected.append(_row(base64.b64decode(variant['contentBase64']), 5, 0))
            if index == 2:
                shift = struct.unpack_from('>Q', blob, 24)[0] - struct.unpack_from('>Q', blobs[1], 24)[0]
                assert shift > 0
                expected.append(_row(blobs[1], 4, shift))
    except (AssertionError, struct.error, ValueError) as error:
        errors.append(type(error).__name__)
    return dict(matched=not errors and rows == expected and len(expected) == 6,
                rows=rows, expected=expected, errors=errors, variant=variant)
