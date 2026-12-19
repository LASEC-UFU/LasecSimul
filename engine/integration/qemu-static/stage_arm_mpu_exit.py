"""Release PMSAv7 private storage only after CPU registration/RCU retirement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    base = Path(__file__).parent
    arm = once(read('target/arm/cpu.c'), '#include "qemu/osdep.h"',
               '#include "qemu/osdep.h"\n#include "lqemu/cpu-lifecycle.h"\n#include "qemu/main-loop.h"')
    outputs['target/arm/cpu.c'] = (arm + '\n#include "lqemu-arm-mpu-exit.inc"\n').encode()
    for own, target in [('arm-mpu-exit.inc', 'target/arm/lqemu-arm-mpu-exit.inc'),
                        ('cpu-mpu-exit.inc', 'lqemu-cpu-mpu-exit.inc')]:
        source = base / own
        outputs[target] = source.read_bytes()
        inputs.append(source)
    inputs.append(Path(__file__).resolve())
