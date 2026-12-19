"""Project unused optional devices and retain the original Ethernet padding.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import re
from stage_fiber_exit import once


def project(read, outputs, inputs):
    header = Path(__file__).parent / 'include/migration/register.h'
    outputs['include/migration/register.h'] = header.read_bytes()
    inputs.extend([header, Path(__file__).resolve()])
    ethernet = read('net/eth.c')
    functions = re.findall(r'^bool eth_pad_short_frame\([^\n]+\n.*?^}\n', ethernet,
                           re.M | re.S)
    if len(functions) != 1:
        raise ValueError('unexpected Ethernet padding source')
    # Preserve the original notice and function, without relicensing either.
    preamble = ethernet.split('#include', 1)[0]
    outputs['net/eth.c'] = (preamble + '#include "qemu/osdep.h"\n'
                           '#include "net/eth.h"\n\n' + functions[0]).encode()
    outputs['net/meson.build'] = once(read('net/meson.build'), "  'checksum.c',", '').encode()
    outputs['hw/nvram/meson.build'] = once(read('hw/nvram/meson.build'),
        "system_ss.add(when: 'CONFIG_AT24C', if_true: files('eeprom_at24c.c'))\n", '').encode()
    return ['net/checksum.c', 'hw/nvram/eeprom_at24c.c']
