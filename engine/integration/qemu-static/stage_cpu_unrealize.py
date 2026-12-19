"""Unrealize stopped M-profile CPUs after TCG flush and before the final RCU join.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    base=Path(__file__).parent
    header=base/'include/lqemu/cpu-lifecycle.h'
    outputs['include/lqemu/cpu-lifecycle.h']=header.read_bytes()
    inputs.append(header)
    for target,own,installed in [('cpu-target.c','cpu-unrealize.inc','lqemu-cpu-unrealize.inc'),
        ('hw/core/reset.c','reset-handler-query.inc','hw/core/lqemu-reset-handler-query.inc'),
        ('hw/arm/armv7m.c','armv7m-reset-exit.inc','hw/arm/lqemu-armv7m-reset-exit.inc'),
        ('migration/savevm.c','vmstate-opaque-query.inc','migration/lqemu-vmstate-opaque-query.inc')]:
        source=base/own
        outputs[installed]=source.read_bytes()
        code=once(read(target),'#include "qemu/osdep.h"','#include "qemu/osdep.h"\n#include "lqemu/cpu-lifecycle.h"')
        outputs[target]=(code+'\n#include "'+Path(installed).name+'"\n').encode()
        inputs.append(source)
    maintenance=once(read('accel/tcg/tb-maint.c'),'#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/cpu-lifecycle.h"')
    outputs['accel/tcg/tb-maint.c']=once(maintenance,'    lqemu_tcg_release_cpu_resources();',
        '    lqemu_tcg_release_cpu_resources();\n    lqemu_cpu_unrealize_prepare();').encode()
    dll=once(read('system/lqemu-dll.c'),'#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/cpu-lifecycle.h"')
    outputs['system/lqemu-dll.c']=once(dll,'        lqemu_mmio_shutdown();',
        '        lqemu_cpu_unrealize_report(result == 1);\n        lqemu_mmio_shutdown();').encode()
    inputs.append(Path(__file__).resolve())
