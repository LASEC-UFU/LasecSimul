"""Remove debug list storage on the stopped owner before TLB retirement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    base = Path(__file__).parent
    for name in ('cpu-common.c', 'accel/tcg/tcg-accel-ops-rr.c', 'system/lqemu-dll.c', 'target/arm/cpu.c'):
        outputs[name] = once(read(name), '#include "qemu/osdep.h"',
            '#include "qemu/osdep.h"\n#include "lqemu/cpu-debug-exit.h"').encode()
    outputs['cpu-common.c'] += b'\n#include "lqemu-cpu-debug-exit.inc"\n'
    outputs['target/arm/cpu.c'] += b'\n#include "lqemu-cpu-debug-arm.inc"\n'
    rr = once(read('accel/tcg/tcg-accel-ops-rr.c'), '#include "lqemu-stop-protocol.inc"',
              '#include "lqemu-stop-protocol.inc"\n#include "lqemu-cpu-debug-stop.inc"')
    outputs['accel/tcg/tcg-accel-ops-rr.c'] = once(rr, '        lqemu_cpu_drain_work(cpu);',
        '        lqemu_cpu_drain_work(cpu);\n        lqemu_cpu_debug_cleanup(cpu);').encode()
    outputs['system/lqemu-dll.c'] = once(read('system/lqemu-dll.c'), '    if (lqemu_inproc_vcpu_exited()) {',
        '    if (lqemu_inproc_vcpu_exited()) {\n        lqemu_cpu_debug_report();').encode()
    for own, target in [('include/lqemu/cpu-debug-exit.h', 'include/lqemu/cpu-debug-exit.h'),
                        ('cpu-debug-exit.inc', 'lqemu-cpu-debug-exit.inc'),
                        ('cpu-debug-arm.inc', 'target/arm/lqemu-cpu-debug-arm.inc'),
                        ('cpu-debug-stop.inc', 'accel/tcg/lqemu-cpu-debug-stop.inc')]:
        source = base / own
        outputs[target] = source.read_bytes()
        inputs.append(source)
    inputs.append(Path(__file__).resolve())
