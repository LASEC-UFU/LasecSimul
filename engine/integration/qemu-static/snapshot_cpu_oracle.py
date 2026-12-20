"""Independent binary oracle for the Cortex-M4 CPU snapshot fixture.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import base64
import hashlib
import struct


def _row(blob, index):
    at, sections = 288, []
    for tag, version in enumerate([1, 22, 4, 3, 1], 1):
        actual, v, size, reserved = struct.unpack_from('>IIII', blob, at)
        assert actual == tag and v == version and not reserved
        sections.append(blob[at+16:at+16+size])
        at += size + 16
    assert at == len(blob)
    common, arm = sections[:2]
    halted, irq = struct.unpack_from('>II', common)
    pending, at = -1, 8
    while common[at] == 5:
        n = common[at+1]
        name = common[at+2:at+2+n].decode()
        version = struct.unpack_from('>I', common, at+2+n)[0]
        assert version == 1
        at += 6+n
        if name == 'cpu_common/exception_index':
            pending = struct.unpack_from('>i', common, at)[0]
            at += 4
        else:
            assert name == 'cpu_common/crash_occurred' and common[at] == 1
            at += 1
    assert common[at:] == b'\0'
    regs = struct.unpack_from('>16I', arm)
    xpsr = struct.unpack_from('>I', arm, 328)[0]
    off = arm[636]
    at = 637

    def node(name, version, size):
        nonlocal at
        n = len(name)
        assert arm[at:at+2] == bytes([5, n]) and arm[at+2:at+2+n] == name.encode()
        assert struct.unpack_from('>I', arm, at+2+n)[0] == version
        at += 6+n
        payload = arm[at:at+size]
        assert len(payload) == size
        at += size
        return payload

    vfp = node('cpu/vfp', 3, 576)
    d0 = struct.unpack_from('>Q', vfp)[0]
    fpscr = struct.unpack_from('>I', vfp, 572)[0]
    m = struct.unpack('>11I', node('cpu/m', 4, 44))
    faultmask, primask = struct.unpack('>II', node('cpu/m/faultmask-primask', 1, 8))
    node('cpu/m/csselr', 1, 8)
    node('cpu/m/scr', 1, 4)
    other_sp = struct.unpack('>I', node('cpu/m/other-sp', 1, 4))[0]
    node('cpu/m/fp', 1, 36)
    rnr = struct.unpack('>I', node('cpu/pmsav7-rnr', 1, 4))[0]
    regions = struct.unpack_from('>I', blob, 60)[0]
    mpu = node('cpu/pmsav7', 1, regions*12)
    base0 = struct.unpack_from('>I', mpu)[0]
    node('cpu/irq-line-state', 1, 4)
    event, crash = struct.unpack_from('>II', blob, 44)
    if event:
        assert node('cpu/event', 1, 1) == b'\1'
    assert arm[at:] == b'\0'
    return [index, regs[0], regs[13], regs[15], xpsr, m[10], pending, irq,
            halted, off, m[2], primask, faultmask, m[1], other_sp, d0,
            fpscr, rnr, base0, event, crash]


def check(artifacts, variant_path, rows):
    variant, expected, errors = None, [], []
    if variant_path.exists():
        data = variant_path.read_bytes()
        variant = dict(path=str(variant_path), size=len(data), sha256=hashlib.sha256(data).hexdigest(),
                       contentBase64=base64.b64encode(data).decode())
    try:
        assert len(artifacts) == 4 and variant is not None
        for index, artifact in enumerate(artifacts):
            expected.append(_row(base64.b64decode(artifact['contentBase64'], validate=True), index))
            if index == 1:
                expected.append(_row(base64.b64decode(variant['contentBase64'], validate=True), 4))
    except (AssertionError, struct.error, ValueError, IndexError) as error:
        errors.append(type(error).__name__)
    return dict(matched=not errors and len(expected) == 5 and rows == expected,
                rows=rows, expected=expected, errors=errors, variant=variant)
