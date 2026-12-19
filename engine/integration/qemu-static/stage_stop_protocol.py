"""Keep the owner fiber available until I/O cleanup has stopped producing work.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    base = Path(__file__).parent
    for name, installed in [('stop-protocol.inc', 'accel/tcg/lqemu-stop-protocol.inc'),
                            ('cpu-cleanup-probe.inc', 'lqemu-cpu-cleanup-probe.inc'),
                            ('include/lqemu/stop-protocol.h', 'include/lqemu/stop-protocol.h')]:
        source = base/name
        outputs[installed] = source.read_bytes()
        inputs.append(source)
    outputs['cpu-common.c'] = (read('cpu-common.c') + '\n#include "lqemu-cpu-cleanup-probe.inc"\n').encode()
    rr = once(read('accel/tcg/tcg-accel-ops-rr.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/stop-protocol.h"')
    rr = once(rr, 'void lqemu_inproc_shutdown(void)',
        '#include "lqemu-stop-protocol.inc"\n\nvoid lqemu_inproc_shutdown(void)')
    rr = once(rr, 'fiber_done:\n    assert(lqemu_inproc_fiber_mode());\n    rr_stop_kick_timer();',
        'fiber_done:\n    assert(lqemu_inproc_fiber_mode());\n    rr_stop_kick_timer();\n    lqemu_inproc_service_io_cleanup();')
    rr = once(rr, '    lqemu_tcg_detach_owner_context();\n    bql_unlock();',
        '    lqemu_tcg_detach_owner_context();\n    lqemu_inproc_owner_detached();\n    bql_unlock();')
    marker = '    fprintf(stderr, "[LQEMU] vcpu fiber exited; RCU reader detached\\n");'
    rr = once(rr, '    lqemu_inproc_owner_detached();\n    bql_unlock();\n'+marker,
        marker+'\n    lqemu_inproc_owner_detached();\n    bql_unlock();')
    outputs['accel/tcg/tcg-accel-ops-rr.c'] = rr.encode()
    dll = once(read('system/lqemu-dll.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/stop-protocol.h"')
    dll = once(dll, '    if (lqemu_inproc_vcpu_exited()) {',
        '    lqemu_inproc_io_cleanup_done();\n    if (lqemu_inproc_vcpu_exited()) {')
    dll += '\nLQEMU_EXPORT unsigned lqemu_stop_protocol(void)\n{\n    return lqemu_inproc_negotiate_stop_protocol();\n}\n'
    outputs['system/lqemu-dll.c'] = dll.encode()
    for name in ('system/simuliface.c', 'system/vnext_b.c'):
        outputs[name] = once(read(name), '#include "qemu/osdep.h"',
            '#include "qemu/osdep.h"\n#include "lqemu/stop-protocol.h"').encode()
    inputs.append(Path(__file__).resolve())
