"""Compose experimental TCG context retirement after the final cache/RCU exit.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    own = Path(__file__).with_name('tcg-context-exit.inc')
    outputs['tcg/lqemu-tcg-context-exit.inc'] = own.read_bytes()
    outputs['tcg/tcg.c'] = (read('tcg/tcg.c') + '\n#include "lqemu-tcg-context-exit.inc"\n').encode()
    header = read('include/lqemu/tcg-lifecycle.h')
    outputs['include/lqemu/tcg-lifecycle.h'] = once(header, '#endif',
        'bool lqemu_tcg_context_release_requested(void);\nvoid lqemu_tcg_detach_owner_context(void);\n'
        'size_t lqemu_tcg_release_contexts(void);\n#endif').encode()
    rr = once(read('accel/tcg/tcg-accel-ops-rr.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/tcg-lifecycle.h"')
    outputs['accel/tcg/tcg-accel-ops-rr.c'] = once(rr, '    current_cpu = NULL;\n    bql_unlock();',
        '    current_cpu = NULL;\n    lqemu_tcg_detach_owner_context();\n    bql_unlock();').encode()
    outputs['system/lqemu-dll.c'] = once(read('system/lqemu-dll.c'),
        'if (result == 1 && lqemu_tcg_release_requested()) lqemu_tcg_release_code();',
        'if (result == 1 && lqemu_tcg_release_requested()) {\n'
        '            if (lqemu_tcg_release_code()) lqemu_tcg_release_contexts();\n        }').encode()
    inputs.extend([own, Path(__file__).resolve()])
