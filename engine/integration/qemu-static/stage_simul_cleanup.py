"""Run normal I/O cleanup before retiring the mapped Core transport.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once
from stage_clock import project_vnext


def project(read, outputs, inputs):
    own = Path(__file__).with_name('simul-cleanup.inc')
    source = once(read('system/simuliface.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/rcu-lifecycle.h"')
    source = once(source, 'int simuMain( int argc, char** argv )',
        '#include "lqemu-simul-cleanup.inc"\n\nint simuMain( int argc, char** argv )')
    source = once(source, '    int status = qemu_main_loop();',
        '    int status = qemu_main_loop();\n    lq_simul_cleanup(status);')
    outputs['system/simuliface.c'] = source.encode()
    outputs['system/lqemu-simul-cleanup.inc'] = own.read_bytes()
    vnext_own = own.with_name('vnext-cleanup.inc')
    vnext = project_vnext(read('system/vnext_b.c'))
    vnext = once(vnext, '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/rcu-lifecycle.h"')
    vnext = once(vnext, 'int vnext_b_main(int argc, char **argv) {\n',
        '#include "lqemu-vnext-cleanup.inc"\n\nint vnext_b_main(int argc, char **argv) {\n')
    vnext = once(vnext, '    qemu_add_vm_change_state_handler(vnext_vm_state, NULL);',
        '    lq_vnext_vm_handler = qemu_add_vm_change_state_handler(vnext_vm_state, NULL);')
    outputs['system/vnext_b.c'] = once(vnext, '    int status = qemu_main_loop();',
        '    int status = qemu_main_loop();\n    lq_vnext_cleanup(status);').encode()
    outputs['system/lqemu-vnext-cleanup.inc'] = vnext_own.read_bytes()
    rr = read('accel/tcg/tcg-accel-ops-rr.c')
    outputs['accel/tcg/tcg-accel-ops-rr.c'] = once(rr,
        '        lqemu_cpu_drain_work(cpu);',
        '        lqemu_cpu_drain_work(cpu);\n'
        '        /* The owning fiber cannot run again. Acknowledge its stop\n'
        '         * before the I/O thread invokes vm_shutdown(). */\n'
        '        cpu->stop = false;\n        cpu->stopped = true;').encode()
    inputs.extend([own, vnext_own, own.with_name('stage_clock.py'), Path(__file__).resolve()])
