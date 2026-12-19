"""Exclude VM device services without changing MCU clocks or Core metrics.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    backends=read('backends/meson.build')
    for name in ('cryptodev.c','cryptodev-builtin.c'):
        backends=once(backends,"  '"+name+"',",'')
    outputs['backends/meson.build']=backends.encode()
    system=read('system/meson.build')
    outputs['system/meson.build']=once(system,"  'balloon.c',","  'lqemu-no-vm-services.c',").encode()
    outputs['stats/meson.build']=b'# No VM stats providers in the MCU library.\n'
    own=Path(__file__).with_name('no-vm-services.c')
    outputs['system/lqemu-no-vm-services.c']=own.read_bytes()
    inputs.extend([own,Path(__file__).resolve()])
    return ['system/balloon.c','backends/cryptodev.c','backends/cryptodev-builtin.c','stats/stats-qmp-cmds.c']
