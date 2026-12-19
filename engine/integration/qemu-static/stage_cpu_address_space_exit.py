"""Retire CPU address spaces while their owner can still service queued commits.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    base=Path(__file__).parent
    header,unit=base/'include/lqemu/cpu-address-space-exit.h',base/'cpu-address-space-exit.inc'
    outputs['include/lqemu/cpu-address-space-exit.h']=header.read_bytes()
    outputs['system/lqemu-cpu-address-space-exit.inc']=unit.read_bytes()
    source=once(read('system/physmem.c'),'#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/cpu-address-space-exit.h"')
    signature='void cpu_address_space_init(CPUState *cpu, int asidx,'
    source=once(source,signature,'static bool lq_cpu_as_retire_all(void);\nstatic void lq_cpu_as_report_release(void);\n\n'+signature)
    source=once(source,'    CPUAddressSpace *newas;','    CPUAddressSpace *newas;\n'
        '    lqemu_cpu_as_retire_hook = lq_cpu_as_retire_all;\n    lqemu_cpu_as_report_hook = lq_cpu_as_report_release;')
    outputs['system/physmem.c']=(source+'\n#include "lqemu-cpu-address-space-exit.inc"\n').encode()
    for name in ('accel/tcg/tcg-accel-ops-rr.c','system/lqemu-dll.c'):
        outputs[name]=once(read(name),'#include "qemu/osdep.h"',
            '#include "qemu/osdep.h"\n#include "lqemu/cpu-address-space-exit.h"').encode()
    dll=read('system/lqemu-dll.c')
    outputs['system/lqemu-dll.c']=once(dll,'        lqemu_mmio_shutdown();',
        '        if (result == 1 && lqemu_cpu_as_report_hook) lqemu_cpu_as_report_hook();\n        lqemu_mmio_shutdown();').encode()
    inputs.extend([header,unit,Path(__file__).resolve()])
