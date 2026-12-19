"""Retire the DLL's mapped transport only after owner, I/O and RCU shutdown.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
from stage_fiber_exit import once


def project(read, outputs, inputs):
    base = Path(__file__).parent
    header, unit = base/'include/lqemu/vnext-lifecycle.h', base/'vnext-release.inc'
    outputs['include/lqemu/vnext-lifecycle.h'] = header.read_bytes()
    outputs['system/lqemu-vnext-release.inc'] = unit.read_bytes()
    source = once(read('system/vnext_b.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/vnext-lifecycle.h"')
    source = once(source, 'static HANDLE vnext_core_event, vnext_artifact_event;',
        'static HANDLE vnext_core_event, vnext_artifact_event;\nstatic HANDLE lq_vnext_mapping;')
    source = once(source, '    uint8_t *base = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);',
        '    lq_vnext_mapping = mapping;\n    uint8_t *base = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0);')
    source = once(source, '        fprintf(stderr, "[VNEXT_B_DIAG] reject=map_view error=%lu\\n", (unsigned long)GetLastError());',
        '        fprintf(stderr, "[VNEXT_B_DIAG] reject=map_view error=%lu\\n", (unsigned long)GetLastError());\n'
        '        CloseHandle(lq_vnext_mapping);\n        lq_vnext_mapping = NULL;')
    outputs['system/vnext_b.c'] = (source+'\n#include "lqemu-vnext-release.inc"\n').encode()
    dll = once(read('system/lqemu-dll.c'), '#include "qemu/osdep.h"',
        '#include "qemu/osdep.h"\n#include "lqemu/vnext-lifecycle.h"')
    outputs['system/lqemu-dll.c'] = once(dll, '        lqemu_mmio_shutdown();',
        '        lqemu_mmio_shutdown();\n        if (result == 1) lqemu_vnext_release_transport();').encode()
    inputs.extend([header, unit, Path(__file__).resolve()])
