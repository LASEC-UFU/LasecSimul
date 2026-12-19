"""Drain CPU requests on their owner before cooperative fiber detachment.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    own = Path(__file__).with_name('cpu-work-drain.inc')
    header = Path(__file__).parent/'include/lqemu/cpu-work.h'
    outputs['cpu-common.c'] = (once(read('cpu-common.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/cpu-work.h"') + '\n#include "lqemu-cpu-work-drain.inc"\n').encode()
    outputs['lqemu-cpu-work-drain.inc'] = own.read_bytes()
    outputs['include/lqemu/cpu-work.h'] = header.read_bytes()
    rr = once(read('accel/tcg/tcg-accel-ops-rr.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/cpu-work.h"')
    anchor = 'fiber_done:\n    assert(lqemu_inproc_fiber_mode());\n    rr_stop_kick_timer();'
    outputs['accel/tcg/tcg-accel-ops-rr.c'] = once(rr, anchor, anchor +
        '\n    CPU_FOREACH(cpu) {\n        current_cpu = cpu;\n        lqemu_cpu_drain_work(cpu);\n    }').encode()
    inputs.extend([own, header, Path(__file__).resolve()])
