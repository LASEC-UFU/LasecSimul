"""Preserve the physical backend notice while fixing its RCU queue ownership.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    own = Path(__file__).with_name('cpu-address-space-retire.inc')
    outputs['system/lqemu-cpu-address-space-retire.inc'] = own.read_bytes()
    source = once(read('system/physmem.c'), 'void cpu_address_space_destroy(CPUState *cpu, int asidx)',
        '#include "lqemu-cpu-address-space-retire.inc"\n\nvoid cpu_address_space_destroy(CPUState *cpu, int asidx)')
    outputs['system/physmem.c'] = once(source, '    g_free_rcu(cpuas->as, rcu);',
        '    lq_cpu_address_space_free_after_retire(cpuas->as);').encode()
    inputs.extend([own, Path(__file__).resolve()])
