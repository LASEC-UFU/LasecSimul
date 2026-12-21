#!/usr/bin/env python3
"""Link a real Thumb slice probe without replacing the accepted EXE or DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import base64
import struct
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def test(build, clock, acceptance=None, probe='prepared', owner_control='normal', debug_control='normal', inventory=None, register_control='normal', system_control='normal', points_control='normal', host_io_control='normal', mapping_control='normal', accounting_control='normal', run_control='normal', reset_control='normal', invalidate_control='normal', atomic_control='normal', snapshot_control='normal', clock_control='normal', restore_control='normal', state_control='normal', temporal_control='normal'):
    if probe != 'owner' and owner_control != 'normal':
        raise ValueError('owner negative controls require the owner probe')
    if probe != 'debug' and debug_control != 'normal':
        raise ValueError('debug negative controls require the debug probe')
    if probe != 'registers' and register_control != 'normal':
        raise ValueError('register negative controls require the register probe')
    if probe != 'system' and system_control != 'normal':
        raise ValueError('system controls require the system probe')
    if probe != 'points' and points_control != 'normal':
        raise ValueError('point controls require the points probe')
    if probe != 'host-io' and host_io_control != 'normal':
        raise ValueError('host IO controls require the host-io probe')
    if probe != 'mapping' and mapping_control != 'normal':
        raise ValueError('mapping controls require the mapping probe')
    if probe != 'accounting' and accounting_control != 'normal':
        raise ValueError('accounting controls require the accounting probe')
    if probe != 'run' and run_control != 'normal':
        raise ValueError('run controls require the run probe')
    if probe != 'reset' and reset_control != 'normal':
        raise ValueError('reset controls require the reset probe')
    if probe != 'invalidate' and invalidate_control != 'normal':
        raise ValueError('invalidate controls require the invalidate probe')
    if probe != 'atomic' and atomic_control != 'normal':
        raise ValueError('atomic controls require the atomic probe')
    if probe != 'snapshot' and snapshot_control != 'normal':
        raise ValueError('snapshot controls require the snapshot probe')
    if probe != 'clock-capture' and clock_control != 'normal':
        raise ValueError('clock controls require the clock-capture probe')
    if probe != 'clock-restore' and restore_control != 'normal':
        raise ValueError('restore controls require the clock-restore probe')
    if probe != 'snapshot' and state_control != 'normal':
        raise ValueError('state controls require the snapshot probe')
    if probe != 'snapshot' and temporal_control != 'normal':
        raise ValueError('temporal controls require the snapshot probe')
    label = probe if owner_control == 'normal' else probe + '-' + owner_control
    if debug_control != 'normal':
        label += '-' + debug_control
    if register_control != 'normal':
        label += '-' + register_control
    if system_control != 'normal':
        label += '-' + system_control
    if points_control != 'normal':
        label += '-' + points_control
    if host_io_control != 'normal':
        label += '-' + host_io_control
    if mapping_control != 'normal':
        label += '-' + mapping_control
    if accounting_control != 'normal':
        label += '-' + accounting_control
    if run_control != 'normal':
        label += '-' + run_control
    if reset_control != 'normal':
        label += '-' + reset_control
    if invalidate_control != 'normal':
        label += '-' + invalidate_control
    if atomic_control != 'normal':
        label += '-' + atomic_control
    if snapshot_control != 'normal':
        label += '-' + snapshot_control
    if clock_control != 'normal':
        label += '-' + clock_control
    if restore_control != 'normal':
        label += '-' + restore_control
    if state_control != 'normal':
        label += '-state-' + state_control
    if temporal_control != 'normal':
        label += '-temporal-' + temporal_control
    root = Path(__file__).resolve().parents[3]
    own = root / 'engine/cpu/tcg'
    fixture = Path(__file__).with_name({'owner': 'tcg-owner-controls-test.c',
                                      'prepared': 'tcg-prepared-run-test.c',
                                      'debug': 'tcg-debug-memory-test.c',
                                      'registers': 'tcg-registers-test.c',
                                      'system': 'tcg-arm-system-test.c',
                                      'points': 'tcg-debug-points-test.c',
                                      'host-io': 'tcg-host-io-test.c',
                                      'mapping': 'tcg-arm-map-test.c',
                                      'accounting': 'tcg-accounting-test.c',
                                      'run': 'tcg-arm-run-test.c',
                                      'reset': 'tcg-arm-reset-test.c',
                                      'invalidate': 'tcg-invalidate-test.c',
                                      'clock-capture': 'tcg-clock-capture-test.c',
                                      'clock-restore': 'tcg-clock-restore-test.c',
                                      'snapshot': 'tcg-arm-snapshot-save-test.c',
                                      'atomic': 'tcg-atomic-test.c'}[probe])
    identity = {name: sha(build / name) for name in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    if acceptance:
        accepted = json.loads(acceptance.read_text())
        if not accepted['passed'] or any(identity[name] != accepted[key] for name, key in
                [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]):
            raise ValueError('component runtime differs from the supplied accepted producer')
    entries = json.loads((build / 'compile_commands.json').read_text())
    entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/target/arm/cpu.c'))
    extras, compile_commands = [], []
    units = [(fixture, 'probe'), (own / 'prepared_run.c', 'slice'), (own / 'exit_gate.c', 'exit-gate')]
    if probe in ('clock-capture', 'clock-restore'):
        units.extend([(own / 'arm_reset.c', 'reset'), (own / 'arm_run.c', 'run'), (own / 'host_io.c', 'host-io')])
    if probe in ('snapshot', 'clock-capture', 'clock-restore'):
        units.append((own / 'clock_wire.c', 'clock-wire'))
    if probe in ('clock-restore', 'snapshot'):
        units.append((own / 'clock_translate.c', 'clock-translate'))
    if probe == 'snapshot':
        units.extend([(own / 'ptimer_snapshot_wire.c', 'ptimer-wire'),
                      (own / 'arm_dwt_clock.c', 'dwt-clock'), (root / 'engine/core/src/events.c', 'events')])
        units.append((own / 'arm_snapshot_state.c', 'state'))
        units.append((own / 'arm_snapshot_temporal.c', 'temporal'))
        units.extend([(own / 'arm_snapshot.c', 'snapshot'), (own / 'arm_snapshot_envelope.c', 'envelope'), (own / 'arm_snapshot_controllers.c', 'controllers'), (own / 'arm_snapshot_cpu.c', 'cpu-snapshot'), (own / 'arm_reset.c', 'reset'), (own / 'arm_run.c', 'run'), (own / 'host_io.c', 'host-io')])
    if probe == 'atomic':
        units.extend([(own / 'arm_run.c', 'run'), (own / 'host_io.c', 'host-io')])
    if probe == 'reset':
        units.extend([(own / 'arm_reset.c', 'reset'), (own / 'arm_run.c', 'run'), (own / 'host_io.c', 'host-io'), (own / 'arm_irq.c', 'irq'), (own / 'arm_system.c', 'system'), (own / 'debug_points.c', 'points')])
    if probe == 'run':
        units.extend([(own / 'arm_run.c', 'run'), (own / 'host_io.c', 'host-io'), (own / 'debug_points.c', 'points'), (own / 'arm_irq.c', 'irq')])
    if probe == 'mapping':
        units.extend([(own / 'arm_map.c', 'mapping'), (own / 'host_io.c', 'host-io')])
    if probe == 'host-io':
        units.append((own / 'host_io.c', 'host-io'))
    if probe == 'points':
        units.append((own / 'debug_points.c', 'points'))
    if probe == 'owner':
        units.append((own / 'arm_irq.c', 'irq'))
    if probe in ('debug', 'invalidate'):
        units.append((own / 'debug_memory.c', 'memory'))
    if probe == 'system':
        units.extend([(own / 'arm_system.c', 'system'), (own / 'arm_irq.c', 'irq')])
    for source, name in units:
        command = list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1] = ['-I' + str(own), '-I' + str(root / 'engine/core/include')]
        obj = build / ('lqemu-tcg-' + label + '-' + clock + '-' + name + '.obj')
        for flag, value in [('-c', str(source)), ('-o', str(obj)),
                            ('-MF', str(obj) + '.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag) + 1] = value
        subprocess.run(command, cwd=entry['directory'], check=True)
        compile_commands.append(command)
        extras.append(obj)
    replacement = None
    if probe in ('registers', 'system'):
        if not inventory or not acceptance or sha(inventory) != accepted['inventorySha256']:
            raise ValueError('register bridge requires the accepted base inventory')
        recorded = json.loads(inventory.read_text())['sources']['gdbstub/gdbstub.c']
        if len(recorded['objects']) != 1:
            raise ValueError('base GDB object not unique')
        gdb_entry = next(e for e in entries if e.get('output', '').replace('\\', '/') == recorded['objects'][0])
        original_source = (Path(gdb_entry['directory']) / gdb_entry['file']).resolve()
        if sha(original_source) != recorded['sha256']:
            raise ValueError('base GDB source differs from accepted inventory')
        component_source = build / ('lqemu-tcg-' + label + '-' + clock + '-gdb.c')
        component_source.write_text('#include "' + original_source.as_posix() + '"\n#include "' + (own / 'registers.inc').as_posix() + '"\n')
        obj = build / ('lqemu-tcg-' + label + '-' + clock + '-gdb.obj')
        command = list(gdb_entry.get('arguments') or shlex.split(gdb_entry['command']))
        command[1:1] = ['-I' + str(own), '-I' + str(root / 'engine/core/include')]
        for flag, value in [('-c', str(component_source)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=gdb_entry['directory'], check=True)
        compile_commands.append(command)
        replacement = {'originalObject': recorded['objects'][0], 'object': obj,
                       'originalSourceSha256': recorded['sha256'], 'componentSourceSha256': sha(component_source)}
    arm_replacement = None
    if probe == 'system':
        recorded = json.loads(inventory.read_text())['sources']['target/arm/gdbstub.c']
        if len(recorded['objects']) != 1:
            raise ValueError('ARM GDB object not unique')
        arm_entry = next(e for e in entries if e.get('output', '').replace('\\', '/') == recorded['objects'][0])
        original = (Path(arm_entry['directory']) / arm_entry['file']).resolve()
        if sha(original) != recorded['sha256']:
            raise ValueError('ARM GDB source differs from accepted inventory')
        text = original.read_text()
        stub = 'static int arm_gdb_set_m_systemreg(CPUState *cs, uint8_t *buf, int reg)\n{\n    return 0; /* TODO */\n}'
        if text.count(stub) != 1:
            raise ValueError('unimplemented ARM system setter is not unique')
        if system_control != 'reference':
            text = text.replace(stub, '#include "' + (own / 'arm_system_gdb.inc').as_posix() + '"')
        component = build / ('lqemu-tcg-' + label + '-' + clock + '-arm-gdb.c')
        component.write_text(text)
        obj = component.with_suffix('.obj')
        command = list(arm_entry.get('arguments') or shlex.split(arm_entry['command']))
        command[1:1] = ['-I' + str(own), '-iquote', str(original.parent)]
        for flag, value in [('-c', str(component)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=arm_entry['directory'], check=True)
        compile_commands.append(command)
        arm_replacement = {'originalObject': recorded['objects'][0], 'object': obj,
                           'originalSourceSha256': recorded['sha256'], 'componentSourceSha256': sha(component)}
    tlb_replacement = None
    if probe == 'mapping':
        if not inventory or not acceptance or sha(inventory) != accepted['inventorySha256']:
            raise ValueError('mapping bridge requires the accepted base inventory')
        recorded = json.loads(inventory.read_text())['sources']['target/arm/tcg/tlb_helper.c']
        if len(recorded['objects']) != 1:
            raise ValueError('ARM TLB object not unique')
        tlb_entry = next(e for e in entries if e.get('output', '').replace('\\', '/') == recorded['objects'][0])
        original = (Path(tlb_entry['directory']) / tlb_entry['file']).resolve()
        if sha(original) != recorded['sha256']:
            raise ValueError('ARM TLB source differs from accepted inventory')
        component = build / ('lqemu-tcg-' + label + '-' + clock + '-arm-tlb.c')
        component.write_text('#include "' + original.as_posix() + '"\n#include "' + (own / 'arm_map_fault.inc').as_posix() + '"\n')
        obj = component.with_suffix('.obj')
        command = list(tlb_entry.get('arguments') or shlex.split(tlb_entry['command']))
        command[1:1] = ['-I' + str(own), '-I' + str(root / 'engine/core/include')]
        for flag, value in [('-c', str(component)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=tlb_entry['directory'], check=True)
        compile_commands.append(command)
        tlb_replacement = {'originalObject': recorded['objects'][0], 'object': obj,
                           'originalSourceSha256': recorded['sha256'], 'componentSourceSha256': sha(component)}
    clock_replacement = None
    if probe in ('clock-capture', 'clock-restore', 'snapshot'):
        if not inventory or not acceptance or sha(inventory) != accepted['inventorySha256']:
            raise ValueError('clock capture requires the accepted inventory')
        recorded = json.loads(inventory.read_text())['sources']['accel/tcg/icount-common.c']
        if len(recorded['objects']) != 1:
            raise ValueError('native icount object not unique')
        clock_entry = next(e for e in entries if e.get('output', '').replace('\\', '/') == recorded['objects'][0])
        original = (Path(clock_entry['directory']) / clock_entry['file']).resolve()
        if sha(original) != recorded['sha256']:
            raise ValueError('icount source differs from accepted inventory')
        component = build / ('lqemu-tcg-' + label + '-' + clock + '-clock.c')
        component.write_text('#include "' + original.as_posix() + '"\n#include "' + (own / 'clock_capture.inc').as_posix() + '"\n' + ('#include "' + (own / 'clock_restore.inc').as_posix() + '"\n' if probe == 'clock-restore' else ''))
        obj = component.with_suffix('.obj')
        command = list(clock_entry.get('arguments') or shlex.split(clock_entry['command']))
        command[1:1] = ['-I' + str(own), '-I' + str(root / 'engine/core/include')]
        for flag, value in [('-c', str(component)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=clock_entry['directory'], check=True)
        compile_commands.append(command)
        clock_replacement = dict(originalObject=recorded['objects'][0], object=obj,
                                 originalSourceSha256=recorded['sha256'], componentSourceSha256=sha(component))
    nvic_replacement = None
    if probe == 'snapshot':
        recorded = json.loads(inventory.read_text())['sources']['hw/intc/armv7m_nvic.c']
        if len(recorded['objects']) != 1:
            raise ValueError('native NVIC object not unique')
        nvic_entry = next(e for e in entries if e.get('output', '').replace('\\', '/') == recorded['objects'][0])
        original = (Path(nvic_entry['directory']) / nvic_entry['file']).resolve()
        if sha(original) != recorded['sha256']:
            raise ValueError('NVIC source differs from accepted inventory')
        component = build / ('lqemu-tcg-' + label + '-' + clock + '-nvic.c')
        component.write_text('#include "' + original.as_posix() + '"\n#include "' + (own / 'arm_snapshot_irq.inc').as_posix() + '"\n')
        obj = component.with_suffix('.obj')
        command = list(nvic_entry.get('arguments') or shlex.split(nvic_entry['command']))
        command[1:1] = ['-I' + str(own), '-I' + str(root / 'engine/core/include')]
        for flag, value in [('-c', str(component)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=nvic_entry['directory'], check=True)
        compile_commands.append(command)
        nvic_replacement = dict(originalObject=recorded['objects'][0], object=obj,
                                originalSourceSha256=recorded['sha256'], componentSourceSha256=sha(component))
    snapshot_replacements = []
    if probe == 'snapshot':
        for source_name,kind in [('hw/core/ptimer.c','ptimer'),('hw/misc/armv7m_dwt.c','dwt')]:
            recorded=json.loads(inventory.read_text())['sources'][source_name]
            if len(recorded['objects'])!=1:raise ValueError('snapshot source object not unique')
            native=next(e for e in entries if e.get('output','').replace('\\','/')==recorded['objects'][0])
            original=(Path(native['directory'])/native['file']).resolve()
            if sha(original)!=recorded['sha256']:raise ValueError('snapshot native source differs')
            if kind=='ptimer':
                includes=['qemu/osdep.h','hw/ptimer.h','migration/vmstate.h','qemu/host-utils.h',
                          'exec/replay-core.h','sysemu/cpu-timers.h','sysemu/qtest.h','block/aio.h','hw/clock.h','qemu/main-loop.h','ptimer_core.h']
                text=''.join('#include "'+h+'"\n' for h in includes)
                text+='static int64_t lq_ptimer_core_clock(ptimer_state *, QEMUClockType);\n'
                text+='static void lq_ptimer_core_mod(ptimer_state *, int64_t);\n'
                text+='static void lq_ptimer_core_del(ptimer_state *);\nstatic void lq_ptimer_core_free(ptimer_state *);\n'
                macros={'qemu_clock_get_ns(id)':'lq_ptimer_core_clock(s,id)',
                        'timer_mod(timer,expires)':'lq_ptimer_core_mod(s,expires)','timer_del(timer)':'lq_ptimer_core_del(s)',
                        'timer_free(timer)':'lq_ptimer_core_free(s)','vmstate_ptimer':'lq_retained_vmstate_ptimer'}
                text+=''.join('#define '+k+' '+v+'\n' for k,v in macros.items())
                text+='#include "'+original.as_posix()+'"\n'
                text+=''.join('#undef '+k.split('(')[0]+'\n' for k in macros)
                text+='#include "'+(own/'ptimer_core.inc').as_posix()+'"\n#include "'+(own/'ptimer_snapshot.inc').as_posix()+'"\n'
            else:
                text='#include "qemu/osdep.h"\n#include "arm_dwt_clock.h"\n#define qemu_clock_get_ns(id) lq_tcg_arm_dwt_clock(s,id)\n'
                text+='#include "'+original.as_posix()+'"\n'
            component=build/('lqemu-tcg-'+label+'-'+clock+'-'+kind+'.c');component.write_text(text)
            obj=component.with_suffix('.obj');command=list(native.get('arguments') or shlex.split(native['command']))
            command[1:1]=['-I'+str(own),'-I'+str(root/'engine/core/include')]
            for flag,value in [('-c',str(component)),('-o',str(obj)),('-MF',str(obj)+'.d'),('-MQ',str(obj))]:
                if flag in command:command[command.index(flag)+1]=value
            subprocess.run(command,cwd=native['directory'],check=True);compile_commands.append(command)
            snapshot_replacements.append(dict(originalObject=recorded['objects'][0],object=obj,
                originalSourceSha256=recorded['sha256'],componentSourceSha256=sha(component)))
    objects = shlex.split((build / 'lqemu.rsp').read_text())
    main = [obj for obj in objects if obj.endswith('system_main.c.obj')]
    if len(main) != 1:
        raise ValueError('main object not unique')
    fingerprint = {obj: sha(build / obj) for obj in objects if obj != main[0]}
    objects[objects.index(main[0])] = str(extras[0])
    objects.extend(str(obj) for obj in extras[1:])
    for item in snapshot_replacements:
        old=item['originalObject']
        if objects.count(old)!=1:raise ValueError('snapshot replacement not unique')
        objects[objects.index(old)]=str(item['object'])
    if replacement:
        old = replacement['originalObject']
        if objects.count(old) != 1:
            raise ValueError('GDB dispatcher not unique in linked runtime')
        objects[objects.index(old)] = str(replacement['object'])
    if arm_replacement:
        old = arm_replacement['originalObject']
        if objects.count(old) != 1:
            raise ValueError('ARM GDB dispatcher not unique in linked runtime')
        objects[objects.index(old)] = str(arm_replacement['object'])
    if tlb_replacement:
        old = tlb_replacement['originalObject']
        if objects.count(old) != 1:
            raise ValueError('ARM TLB helper not unique in linked runtime')
        objects[objects.index(old)] = str(tlb_replacement['object'])
    if clock_replacement:
        old = clock_replacement['originalObject']
        if objects.count(old) != 1:
            raise ValueError('icount object not unique in runtime')
        objects[objects.index(old)] = str(clock_replacement['object'])
    if nvic_replacement:
        old = nvic_replacement['originalObject']
        if objects.count(old) != 1:
            raise ValueError('NVIC object not unique in runtime')
        objects[objects.index(old)] = str(nvic_replacement['object'])
    rsp = build / ('lqemu-tcg-' + label + '-' + clock + '-test.rsp')
    rsp.write_text(' '.join(shlex.quote(obj) for obj in objects))
    target = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',
                       (build / 'build.ninja').read_text(), re.M)
    flags = re.search(r'^ LINK_ARGS = (.+)$', target[1], re.M)[1]
    exe = build / ('lqemu-tcg-' + label + '-' + clock + '-test.exe')
    link_command = ['cc', '-m64', '@' + str(rsp), *shlex.split(flags),
                    '-Wl,--wrap=tcg_cpu_exec', '-o', str(exe)]
    if probe == 'owner':
        link_command += ['-Wl,--wrap=lq_tcg_request_exit', '-Wl,--wrap=lq_tcg_arm_set_irq']
    if probe == 'debug':
        link_command += ['-Wl,--wrap=lq_tcg_arm_debug_memory']
    if probe == 'registers':
        link_command += ['-Wl,--wrap=lq_tcg_gdb_get_le', '-Wl,--wrap=lq_tcg_gdb_set_le']
    if probe == 'system':
        link_command += ['-Wl,--wrap=lq_tcg_arm_system_write', '-Wl,--wrap=arm_rebuild_hflags']
    if probe == 'points':
        link_command += ['-Wl,--wrap=lq_tcg_breakpoint', '-Wl,--wrap=lq_tcg_watchpoint']
    if probe == 'host-io':
        link_command += ['-Wl,--wrap=lq_tcg_host_run_prepared', '-Wl,--wrap=lq_tcg_request_exit', '-Wl,--wrap=lq_tcg_host_region_init',
                         '-Wl,--wrap=lq_tcg_run_prepared_retractable']
    if probe == 'mapping':
        link_command += ['-Wl,--wrap=arm_cpu_tlb_fill_align', '-Wl,--defsym=__wrap_arm_cpu_tlb_fill_align=lq_tcg_arm_map_tlb_fill',
                         '-Wl,--wrap=lq_tcg_arm_map_add', '-Wl,--wrap=lq_tcg_arm_map_remove']
    if probe == 'accounting':
        link_command += ['-Wl,--wrap=lq_tcg_run_prepared']
    if probe == 'run':
        link_command += ['-Wl,--wrap=lq_tcg_arm_run_prepared', '-Wl,--wrap=lq_tcg_arm_runner_request_exit']
    if probe == 'reset':
        link_command += ['-Wl,--wrap=lq_tcg_arm_reset', '-Wl,--wrap=resettable_reset']
    if probe == 'invalidate':
        link_command += ['-Wl,--wrap=lq_tcg_arm_invalidate', '-Wl,--wrap=tb_invalidate_phys_range']
    if probe == 'atomic':
        link_command += ['-Wl,--wrap=cpu_exec_step_atomic', '-Wl,--wrap=lq_tcg_arm_runner_request_exit', '-Wl,--wrap=lq_tcg_arm_run_resolved']
    if probe in ('clock-capture', 'clock-restore'):
        link_command += ['-Wl,--wrap=lq_tcg_clock_capture', '-Wl,--wrap=lq_tcg_clock_decode']
    if probe == 'clock-restore':
        link_command += ['-Wl,--wrap=lq_tcg_clock_restore', '-Wl,--wrap=lq_tcg_clock_translate']
    if probe == 'snapshot':
        link_command += ['-Wl,--wrap=lq_tcg_arm_save', '-Wl,--wrap=vmstate_save_state', '-Wl,--wrap=vmstate_load_state', '-Wl,--wrap=lq_tcg_arm_snapshot_envelope', '-Wl,--wrap=lq_tcg_arm_snapshot_controllers', '-Wl,--wrap=lq_tcg_arm_snapshot_cpu', '-Wl,--wrap=lq_tcg_arm_snapshot_state', '-Wl,--wrap=lq_tcg_arm_snapshot_temporal']
    subprocess.run(link_command, cwd=build, check=True)
    command = [str(exe), '-M', 'stm32f405-simul', '-S', '-nodefaults',
               '-display', 'none', '-monitor', 'none', '-serial', 'null',
               '-icount', 'shift=0,align=off,sleep=off']
    snapshot_dir = build / ('lqemu-tcg-' + label + '-' + clock + '-snapshots')
    if probe == 'snapshot':
        snapshot_dir.mkdir(exist_ok=True)
        (snapshot_dir / 'controller-muldiv.bin').unlink(missing_ok=True)
        (snapshot_dir / 'cpu-async.bin').unlink(missing_ok=True)
        for old in snapshot_dir.glob('temporal-*.bin'):
            old.unlink()
        for old in snapshot_dir.glob('joined-*.bin'):
            old.unlink()
        for i in range(4):
            (snapshot_dir / ('snapshot-' + str(i) + '.bin')).unlink(missing_ok=True)
    timed_out = False
    try:
        run = subprocess.run(command, cwd=build, capture_output=True, text=True, timeout=30,
                             env=dict(os.environ, LASECSIMUL_LQEMU_CLOCK=clock,
                                      LQEMU_TCG_OWNER_CONTROL=owner_control,
                                      LQEMU_TCG_DEBUG_CONTROL=debug_control,
                                      LQEMU_TCG_REGISTER_CONTROL=register_control,
                                      LQEMU_TCG_SYSTEM_CONTROL=system_control,
                                      LQEMU_TCG_POINTS_CONTROL=points_control,
                                      LQEMU_TCG_HOST_IO_CONTROL=host_io_control,
                                      LQEMU_TCG_MAPPING_CONTROL=mapping_control,
                                      LQEMU_TCG_ACCOUNTING_CONTROL=accounting_control,
                                      LQEMU_TCG_RUN_CONTROL=run_control,
                                      LQEMU_TCG_RESET_CONTROL=reset_control,
                                      LQEMU_TCG_INVALIDATE_CONTROL=invalidate_control,
                                      LQEMU_TCG_ATOMIC_CONTROL=atomic_control,
                                      LQEMU_TCG_SNAPSHOT_CONTROL=snapshot_control,
                                      LQEMU_TCG_SNAPSHOT_DIR=str(snapshot_dir),
                                      LQEMU_TCG_CLOCK_CONTROL=clock_control,
                                      LQEMU_TCG_RESTORE_CONTROL=restore_control, LQEMU_TCG_STATE_CONTROL=state_control, LQEMU_TCG_TEMPORAL_CONTROL=temporal_control))
    except subprocess.TimeoutExpired as error:
        def decoded(value):
            return value.decode(errors='replace') if isinstance(value, bytes) else value or ''
        run = subprocess.CompletedProcess(command, -1, decoded(error.stdout), decoded(error.stderr))
        timed_out = True
    output = run.stdout + run.stderr
    print(output if len(output) <= 16000 else output[:8000] +
          '\n[component output clipped; complete output retained in result JSON]\n' + output[-8000:])
    rows = [json.loads(row) for row in re.findall(r'^TCG slice row: (.+)$', output, re.M)]
    marker = re.search(r'TCG prepared slices: stages=(\d+) slots=(\d+) checks=(\d+)', output)
    refill = re.search(r'TCG slice refill: maximum_granted=(\d+) maximum_slots=(\d+)', output)
    expected = [0, 1, 2, 3, 7, 31, 255, 65535, 65536, 70001]
    cumulative = 0
    oracle_matches = True
    for row in rows:
        cumulative += row['budget']
        pc = 0x20001000 if not cumulative else 0x20001002 if cumulative % 2 else 0x20001004
        r0 = cumulative // 2 if cumulative else 0xdeadbeef
        oracle_matches &= row['pc'] == pc and row['r0'] == r0
    passed = (run.returncode == 0 and bool(marker) and bool(refill) and oracle_matches and len(rows) == len(expected)
              and [row['budget'] for row in rows] == expected
              and all(row['delivered'] == row['budget'] for row in rows)
              and int(marker[1]) == len(expected) and int(marker[2]) == sum(expected) + 12
              and int(refill[1]) >= 65536 and int(refill[2]) >= 65536
              and 'TCG slice controls: contexts=1 pending=1 clamp=1 mmio=1 sleep=1 zero=1' in output)
    owner_marker = re.search(r'TCG owner controls: passed=1 checks=(\d+) foreign_running=1 foreign_irq_rejected=1', output)
    if probe == 'owner':
        passed = (run.returncode == 0 and bool(owner_marker)
                  and 'TCG foreign exit: slots=1 reads=1 pc=536875010 r0=5' in output
                  and 'TCG foreign resume: slots=8 r0=6' in output
                  and 'TCG IRQ wake: slots=32 sleep_probes=1 pulses=1 thread_r6=1 handler_r7=1 exception=0' in output)
    debug_marker = re.search(r'TCG debug memory: checks=(\d+) refusals=(\d+) callbacks=0 old_r0=1 patched_r0=7', output)
    if probe == 'debug':
        passed = run.returncode == 0 and bool(debug_marker) and int(debug_marker[2]) >= 7
    register_marker = re.search(r'TCG registers: checks=(\d+) core=16 dregs=16 system=6 unsupported_write=1 integer_r0=10 fp_r0=1065353216', output)
    if probe == 'registers':
        passed = run.returncode == 0 and bool(register_marker)
    system_marker = re.search(r'TCG M-system: checks=(\d+) phases=8 handler_control=1 privilege=1 stack_banks=1 irq_masks=3', output)
    if probe == 'system':
        passed = run.returncode == 0 and bool(system_marker)
    points_marker = re.search(r'TCG points: checks=(\d+) stops=3 breakpoint=1 write=1 read=1 resumed=1', output)
    if probe == 'points':
        passed = run.returncode == 0 and bool(points_marker)
    host_io_marker = re.search(r'TCG host IO: checks=(\d+) phases=4 cycles=70037 events=28 exits=2 split=1 hints_uncached=1 refill=70001', output)
    host_io_events = [dict(zip(['phase', 'event', 'address', 'size', 'cycle', 'write', 'exit'], map(int, row)))
                      for row in re.findall(r'TCG host IO event: phase=(\d+) event=(\d+) address=(\d+) size=(\d+) cycle=(\d+) write=(\d+) exit=(\d+)', output)]
    host_io_expected = []
    for phase, origin in enumerate([0, 9, 18, 70028]):
        for event, (offset, size, tick, write) in enumerate(zip([0, 0, 4, 4, 6, 6, 0], [4, 4, 1, 1, 2, 2, 4], [1, 3, 4, 5, 6, 7, 8], [1, 0, 1, 0, 1, 0, 0])):
            host_io_expected.append(dict(phase=phase, event=event, address=0x60000000+(phase%2)*4096+offset, size=size, cycle=origin+tick, write=write, exit=int((phase==0 and event==0) or (phase==1 and event==1))))
    if probe == 'host-io':
        passed = run.returncode == 0 and bool(host_io_marker) and host_io_events == host_io_expected
        if host_io_control.startswith('retract'):
            passed = passed and bool(re.search(r'TCG host IO retraction: calls=4 slices=3 removed=\d+ large=1',output))
    mapping_marker = re.search(r'TCG map: checks=(\d+) phases=7 remap_r0=9 direct_ram=1 mmio=2 faults=4 subpage=1 detached=1', output)
    if probe == 'mapping':
        passed = run.returncode == 0 and bool(mapping_marker)
    accounting_marker = re.search(r'TCG accounting: checks=(\d+) cycles=17 instructions=12 skip=5 wfi=1 halted=1 zero=1', output)
    if probe == 'accounting':
        passed = run.returncode == 0 and bool(accounting_marker) and 'phase=0 cycles=8 instructions=3 r0=8 pc=536875012' in output and 'phase=1 cycles=8 instructions=8 r0=8 pc=536875012' in output
    run_marker = re.search(r'TCG run: checks=(\d+) phases=14 stops=7 foreign=1 mmio=1 step=1 service=1 wake=1 lockup=1', output)
    run_rows = [dict(zip(['phase', 'stop', 'cycles', 'instructions', 'pc', 'exception'], map(int, row)))
                for row in re.findall(r'TCG run row: phase=(\d+) stop=(\d+) cycles=(\d+) instructions=(\d+) pc=(\d+) exception=(\d+)', output)]
    run_expected = []
    for phase, (stop, cycles, offset, exception) in enumerate(zip(
            [0, 0, 3, 5, 4, 0, 2, 2, 2, 2, 2, 1, 0, 6],
            [0, 2, 0, 1, 0, 1, 3, 1, 0, 2, 0, 1, 16, 1],
            [0, 4, 0, 2, 0x20, 0x22, 0x46, 0x42, 0, 4, 0, 0x62, 0x62, 0x80],
            [65536, 65536, 65538, 65538, 65538, 65536, 65536, 65536, 65536, 65536, 65536, 65537, 65536, 65537])):
        run_expected.append(dict(phase=phase, stop=stop, cycles=cycles, instructions=cycles, pc=0x20001000+offset, exception=exception))
    if probe == 'run':
        passed = run.returncode == 0 and bool(run_marker) and 'Cortex-M Lockup:' in output and run_rows == run_expected
    reset_marker = re.search(r'TCG reset: checks=(\d+) resets=6 power=3 system=3 memory=1 peripheral=1 levels=1 active=1 sleep=1 watch=1 lockup=1 no_phantom=1', output)
    reset_states = [dict(zip(['kind', 'cycles', 'irq', 'raw', 'pc'], map(int, row)))
                    for row in re.findall(r'TCG reset state: kind=(\d+) cycles=(\d+) irq=(\d+) raw=(\d+) pc=(\d+)', output)]
    reset_expected = [dict(kind=kind, cycles=cycles, irq=irq, raw=raw, pc=0x20001000)
                      for kind, cycles, irq, raw in [(0, 0, 0, 0), (1, 2, 1, 2), (0, 0, 0, 2), (1, 3, 0, 5), (1, 5, 0, 7), (0, 0, 0, 8)]]
    if probe == 'reset':
        passed = run.returncode == 0 and bool(reset_marker) and 'Cortex-M Lockup:' in output and 'TCG reset native total: instructions=10' in output and reset_states == reset_expected
    invalidate_marker = re.search(r'TCG invalidate: checks=(\d+) phases=6 physical=1 alias=1 rom=1 spanning=1 refused_without_effect=1 callbacks=0', output)
    invalidate_rows = [tuple(map(int, row)) for row in re.findall(r'TCG invalidate row: phase=(\d+) r0=(\d+) expected=(\d+) pc=(\d+)', output)]
    if probe == 'invalidate':
        invalidate_expected = [(i, value, value, pc+2) for i, (value, pc) in enumerate(zip([1, 1, 7, 7, 3, 9], [0x60000000, 0x61000000, 0x60000000, 0x61000000, 0x60004000, 0x60004000]))]
        passed = run.returncode == 0 and bool(invalidate_marker) and invalidate_rows == invalidate_expected
    atomic_marker = re.search(r'TCG atomic: checks=(\d+) phases=8 serial=1 native_fallback=1 budget=1 deferred_exit=1 resume=1 mmio_exit=1 exclusive_writes=4 instructions=15 unknown_service=1', output)
    atomic_rows = [dict(zip(['phase', 'valid', 'stop', 'cycles', 'instructions', 'services', 'cell', 'writes', 'pc'], map(int, row)))
                   for row in re.findall(r'TCG atomic row: phase=(\d+) valid=(\d+) stop=(\d+) cycles=(\d+) instructions=(\d+) services=(\d+) cell=(\d+) writes=(\d+) pc=(\d+)', output)]
    atomic_expected = []
    for phase, (valid, stop, cycles, services, cell, writes, offset) in enumerate([
            (1,0,3,0,17,1,10), (1,0,3,1,17,1,10), (1,0,2,0,16,0,6), (1,0,1,1,17,1,10),
            (1,2,2,0,16,0,6), (1,0,1,1,17,1,10), (1,2,3,1,17,1,10), (0,0,0,0,16,0,0)]):
        atomic_expected.append(dict(phase=phase, valid=valid, stop=stop, cycles=cycles, instructions=cycles, services=services, cell=cell, writes=writes, pc=0x20001000+offset))
    if probe == 'atomic':
        passed = run.returncode == 0 and bool(atomic_marker) and 'TCG atomic native:' in output and atomic_rows == atomic_expected
    snapshot_marker = re.search(r'TCG snapshot save: checks=(\d+) snapshots=4 trusted_roundtrips=(\d+) native_instructions=5', output)
    snapshot_rows = [list(map(int, row)) for row in re.findall(
        r'TCG snapshot row: index=(\d+) cycles=(\d+) r0=(\d+) pc=(\d+) halted=(\d+) event=(\d+)', output)]
    snapshot_expected = [[0,2,8,0x20001004,0,0], [1,2,0x12345678,0x20001004,0,1],
                         [2,4,0,0x20001024,1,0], [3,5,0,0x20001040,1,0]]
    snapshot_execution = [list(map(int, row)) for row in re.findall(
        r'TCG snapshot execute: phase=(\d+) cycles=(\d+) instructions=(\d+) raw_before=(\d+) raw_after=(\d+)', output)]
    envelope_marker = re.search(r'TCG snapshot envelope: cases=(\d+) later=1 body_validation=0', output)
    envelope_later = [list(map(int, row)) for row in re.findall(r'TCG envelope later: saved=(\d+) now=(\d+) shift=(\d+) cycles=2', output)]
    controller_marker = re.search(r'TCG snapshot controllers: cases=(\d+) later_active=1 muldiv=1 cpu_validation=0', output)
    controller_rows = [list(map(int, row)) for row in re.findall(
        r'TCG controller row: index=(\d+) shift=(\d+) enabled=(\d+) last=(-?\d+) next=(-?\d+) expiry=(-?\d+) since=(-?\d+) count=(\d+) limit=(\d+) period=(\d+) frac=(\d+) group=(\d+) cpu_mul=(\d+) cpu_div=(\d+) dwt_mul=(\d+) dwt_div=(\d+)', output)]
    cpu_marker = re.search(r'TCG snapshot CPU: cases=(\d+) async=1 owned=1 aggregate_restore=0', output)
    cpu_rows = [list(map(int, row)) for row in re.findall(
        r'TCG CPU row: index=(\d+) r0=(\d+) sp=(\d+) pc=(\d+) xpsr=(\d+) exception=(\d+) pending=(-?\d+) irq=(\d+) halted=(\d+) off=(\d+) control=(\d+) primask=(\d+) faultmask=(\d+) basepri=(\d+) other_sp=(\d+) d0=(\d+) fpscr=(\d+) rnr=(\d+) base0=(\d+) event=(\d+) crash=(\d+)', output)]
    cpu_oracle = None
    snapshot_clock_oracle = None
    controller_oracle = None
    snapshot_artifacts, snapshot_errors = [], []
    state_oracle = None
    temporal_oracle = None
    if probe == 'snapshot':
        for row in snapshot_rows:
            path = snapshot_dir / ('snapshot-' + str(row[0]) + '.bin')
            data = path.read_bytes()
            artifact = dict(index=row[0], path=str(path), sha256=sha(path), size=len(data),
                            contentBase64=base64.b64encode(data).decode())
            try:
                def u32(offset): return struct.unpack_from('>I', data, offset)[0]
                def u64(offset): return struct.unpack_from('>Q', data, offset)[0]
                assert data[:8] == b'LQARMSS\0' and u32(8) == 2 and u32(12) == len(data)
                assert u32(16) == 288 and u32(20) == 5 and 288 < len(data) < 65536
                assert data[96:160].split(b'\0')[0] == b'cortex-m4-arm-cpu'
                assert u64(32) == row[1] and u32(44) == row[5]
                assert u32(40) == [0,0,2,1][row[0]]
                assert u64(64) == u64(80) and u64(64) > 0
                at, sections = 288, []
                for tag, version in enumerate([1,22,4,3,1], 1):
                    assert at + 16 <= len(data) and u32(at) == tag and u32(at+4) == version and u32(at+12) == 0
                    size = u32(at+8)
                    assert size > 0 and at + 16 + size <= len(data) and data[at+15+size] == 0
                    if tag == 1: assert u32(at+16) == row[4]
                    if tag == 2: assert u32(at+16) == row[2] and u32(at+76) == row[3]
                    if tag == 3:
                        assert size >= 512*6+5
                        assert data[at+16+16*6+3] == (row[0] == 1)
                        assert data[at+16+16*6+5] == (row[0] == 1)
                    sections.append(dict(tag=tag, version=version, size=size))
                    at += 16 + size
                assert at == len(data)
                artifact['sections'] = sections
                artifact['savedNs'] = u64(24)
            except (AssertionError, struct.error) as error:
                snapshot_errors.append(dict(index=row[0], error=type(error).__name__))
            snapshot_artifacts.append(artifact)
        from snapshot_clock_oracle import check as check_clocks
        snapshot_clock_oracle = check_clocks(snapshot_artifacts, clock)
        from snapshot_controller_oracle import check as check_controllers
        controller_oracle = check_controllers(snapshot_artifacts, snapshot_dir / 'controller-muldiv.bin', controller_rows)
        from snapshot_cpu_oracle import check as check_cpu
        cpu_oracle = check_cpu(snapshot_artifacts, snapshot_dir / 'cpu-async.bin', cpu_rows)
        state_marker = re.search(r'TCG joined checks: cases=(\d+) native_irq_states=4 services=4 groups=8 load=0', output)
        from snapshot_state_oracle import check as check_state
        state_oracle = check_state(snapshot_artifacts, snapshot_dir, output)
        from snapshot_temporal_oracle import check as check_temporal
        temporal_oracle = check_temporal(snapshot_artifacts, snapshot_dir, output)
        passed = temporal_oracle['matched'] and 'TCG temporal checks:' in output and state_oracle['matched'] and bool(state_marker) and int(state_marker[1]) >= 1600 and bool(snapshot_marker) and int(snapshot_marker[2]) == 6 and snapshot_clock_oracle['matched'] and bool(cpu_marker) and int(cpu_marker[1]) >= 6000 and cpu_oracle['matched'] and bool(controller_marker) and int(controller_marker[1]) >= 20000 and controller_oracle['matched'] and run.returncode == 0 and bool(snapshot_marker) and snapshot_rows == snapshot_expected and not snapshot_errors and len(snapshot_artifacts) == 4 and bool(envelope_marker) and int(envelope_marker[1]) >= 40000 and len(envelope_later) == 1 and envelope_later[0][1] > envelope_later[0][0] and envelope_later[0][2] == envelope_later[0][1] - envelope_later[0][0] and envelope_later[0][0] == snapshot_artifacts[0]['savedNs'] and envelope_later[0][1] == snapshot_artifacts[2]['savedNs'] and snapshot_execution == [[0,2,2,0,2], [1,1,1,2,3], [1,1,1,3,4], [2,1,1,4,5]]
    snapshot_fault = {'cycles': 'ldq_be_p(buf+24)==now && ldq_be_p(buf+32)==cycles',
                      'omit-nvic': 'n>=NVIC_MAX_VECTORS*6+5',
                      'partial-write': 'short_buf[i]==0xa5',
                      'envelope-magic': 'TCG envelope refusal: case=magic status=0',
                      'envelope-clock': 'TCG envelope refusal: case=clock status=0',
                      'envelope-output': 'TCG envelope refusal: case=magic output_modified=1',
                      'controller-nvic': 'TCG controller refusal: case=nvic-reset status=0',
                      'controller-clock': 'TCG controller refusal: case=controller-clock status=0',
                      'controller-overflow': 'TCG controller refusal: case=controller-overflow status=0',
                      'controller-unshifted': 'TCG controller later phase mismatch',
                      'cpu-pc': 'TCG CPU refusal: case=cpu-pc status=0',
                      'cpu-rnr': 'TCG CPU refusal: case=cpu-rnr status=0',
                      'cpu-unknown': 'TCG CPU refusal: case=cpu-unknown status=0',
                      'clock-own': 'TCG snapshot clock mismatch',
                      'clock-mode': 'TCG envelope refusal: case=clock-mode status=0',
                      'cpu-copy': 'TCG CPU snapshot copy mismatch'}.get(snapshot_control)
    temporal_fault = {'causal': 'TCG temporal refusal: case=future-dwt status=0',
                      'interval': 'TCG temporal refusal: case=timer-interval status=0',
                      'fraction': 'TCG temporal fractional rebase mismatch',
                      'output': 'TCG temporal refusal output modified'}.get(temporal_control)
    state_fault = {'irq-line': 'TCG joined refusal: case=irq-line status=0',
                   'slot': 'TCG joined refusal: case=unused-vector status=0',
                   'service': 'TCG joined service classification mismatch',
                   'output': 'TCG joined refusal: case=irq-line output_modified=1'}.get(state_control)
    clock_marker = re.search(r'TCG clock capture: checks=(\d+) phases=4 own_global_gap=1 fraction=1 unchanged=1', output)
    clock_rows = [list(map(int, row)) for row in re.findall(
        r'TCG clock sample row: phase=(\d+) mode=(\d+) raw=(\d+) global_ns=(\d+) own_bits=(\d+) global_bits=(\d+) period_bits=(\d+) own_ps=(\d+) own_phase=(\d+) global_ps=(\d+) global_phase=(\d+) numerator=(\d+) denominator=(\d+) halted=(\d+)', output)]
    clock_oracle = len(clock_rows) == 4
    for phase, row in enumerate(clock_rows):
        clock_oracle &= row[:4] == [phase, 2 if clock == 'rational' else 1, phase+2, [125,126,126,188][phase]] and row[-1] == (phase >= 2)
        if clock == 'rational':
            clock_oracle &= row[4:7] == [0,0,0] and row[7:13] == [[125000,126000,188500,251000][phase], 124969000 if phase==1 else 0, [125000,126000,126000,188500][phase], 124969000 if phase==1 else 0, 500000000000 if phase==1 else 62500, 499875031 if phase==1 else 1]
        else:
            doubles = [struct.unpack('>d', struct.pack('>Q', word))[0] for word in row[4:7]]
            values = [[125,126.00025,188.50025,251.00025][phase], [125,126.00025,126.00025,188.50025][phase], 1000.25 if phase==1 else 62500]
            clock_oracle &= all(abs(a-b)<1e-9 for a,b in zip(doubles, values)) and row[7:13] == [0]*6
    clock_wire_oracle = None
    if probe in ('clock-capture', 'clock-restore'):
        from snapshot_clock_oracle import check_captures
        wire_rows = re.findall(r'TCG clock wire row: phase=(\d+) hex=([0-9a-f]{256})', output)
        clock_wire_oracle = check_captures(wire_rows, clock_rows)
        passed = run.returncode == 0 and bool(clock_marker) and clock_oracle and clock_wire_oracle['matched']
    restore_oracle = None
    if probe == 'clock-restore':
        from clock_restore_oracle import check as check_restore
        restore_oracle = check_restore(output)
        passed = passed and restore_oracle['matched'] and 'TCG clock restore: phases=4 validate_only=1 global_unchanged=1 raw_unchanged=1' in output
    restore_fault = {'drop-apply': 'TCG clock restore mismatch', 'drop-phase': 'TCG clock restore mismatch',
                     'foreign': 'TCG clock restore foreign context accepted',
                     'output': 'TCG clock translate refusal output modified'}.get(restore_control)
    clock_fault = {'global-as-own': 'out.own.now_ps==own[phase]',
                   'drop-fraction': 'out.own.phase==(phase==1 ? 124969000 : 0)',
                   'wire-own': 'TCG clock wire mismatch: phase=2',
                   'wire-fraction': 'TCG clock wire mismatch: phase=1',
                   'wire-output': 'TCG clock wire refusal output modified',
                   'error-output': '!memcmp(&out,&before,sizeof(out))'}.get(clock_control)
    if clock == 'legacy' and clock_control in ('global-as-own', 'drop-fraction'):
        clock_fault = 'fabs(out.legacy_own_ns-own[phase])<1e-9'
    if any(sha(build / obj) != digest for obj, digest in fingerprint.items()) or any(sha(build / name) != digest for name, digest in identity.items()):
        raise ValueError('accepted runtime changed while executing the component probe')
    return {'passed': passed, 'returncode': run.returncode, 'command': command,
            'probe': probe, 'ownerControl': owner_control, 'timedOut': timed_out,
            'debugControl': debug_control,
            'registerControl': register_control,
            'systemControl': system_control, 'pointsControl': points_control,
            'snapshotTemporalControl': temporal_control, 'snapshotTemporalOracle': temporal_oracle,
            'snapshotTemporalExpectedFaultDetected': bool(temporal_fault and temporal_fault in output),
            'snapshotTemporalSourceSha256': sha(own / 'arm_snapshot_temporal.c') if nvic_replacement else None,
            'snapshotTemporalHeaderSha256': sha(own / 'arm_snapshot_temporal.h') if nvic_replacement else None,
            'snapshotTemporalFixtureSha256': sha(Path(__file__).with_name('tcg-snapshot-temporal-test.inc')) if nvic_replacement else None,
            'snapshotTemporalOracleSha256': sha(Path(__file__).with_name('snapshot_temporal_oracle.py')) if nvic_replacement else None,
            'snapshotTrustedRoundtrips': int(snapshot_marker[2]) if snapshot_marker else None,
            'snapshotStateControl': state_control, 'snapshotStateOracle': state_oracle,
            'snapshotStateExpectedFaultDetected': bool(state_fault and state_fault in output),
            'snapshotStateSourceSha256': sha(own / 'arm_snapshot_state.c') if nvic_replacement else None,
            'snapshotStateHeaderSha256': sha(own / 'arm_snapshot_state.h') if nvic_replacement else None,
            'snapshotIrqGlueSha256': sha(own / 'arm_snapshot_irq.inc') if nvic_replacement else None,
            'snapshotStateFixtureSha256': sha(Path(__file__).with_name('tcg-snapshot-state-test.inc')) if nvic_replacement else None,
            'snapshotStateOracleSha256': sha(Path(__file__).with_name('snapshot_state_oracle.py')) if nvic_replacement else None,
            'replacedNvicObject': ({**{k:v for k,v in nvic_replacement.items() if k != 'object'}, 'originalObjectSha256': fingerprint[nvic_replacement['originalObject']]} if nvic_replacement else None),
            'clockRestoreControl': restore_control, 'clockRestoreOracle': restore_oracle,
            'clockRestoreExpectedFaultDetected': bool(restore_fault and restore_fault in output),
            'clockRestoreSourceSha256': sha(own / 'clock_restore.inc') if probe == 'clock-restore' else None,
            'clockTranslateSourceSha256': sha(own / 'clock_translate.c') if probe in ('clock-restore', 'snapshot') else None,
            'clockRestoreHeaderSha256': sha(own / 'clock_restore.h') if probe in ('clock-restore', 'snapshot') else None,
            'clockRestoreFixtureSha256': sha(Path(__file__).with_name('tcg-clock-restore-cases.inc')) if probe == 'clock-restore' else None,
            'clockCaptureFixtureSha256': sha(Path(__file__).with_name('tcg-clock-capture-test.c')) if probe == 'clock-restore' else None,
            'clockRestoreOracleSha256': sha(Path(__file__).with_name('clock_restore_oracle.py')) if probe == 'clock-restore' else None,
            'clockWireOracle': clock_wire_oracle,
            'clockControl': clock_control, 'clockRows': clock_rows if probe in ('clock-capture', 'clock-restore') else None,
            'clockOracleMatched': clock_oracle if probe in ('clock-capture', 'clock-restore') else None,
            'clockExpectedFaultDetected': bool(clock_fault and clock_fault in output),
            'clockGlueSha256': sha(own / 'clock_capture.inc') if clock_replacement else None,
            'clockHeaderSha256': sha(own / 'clock_capture.h') if clock_replacement else None,
            'replacedClockObject': ({**{k:v for k,v in clock_replacement.items() if k != 'object'}, 'originalObjectSha256': fingerprint[clock_replacement['originalObject']]} if clock_replacement else None),
            'snapshotClockOracle': snapshot_clock_oracle,
            'clockWireSourceSha256': sha(own / 'clock_wire.c') if clock_replacement else None,
            'clockWireHeaderSha256': sha(own / 'clock_wire.h') if clock_replacement else None,
            'snapshotClockOracleSha256': sha(Path(__file__).with_name('snapshot_clock_oracle.py')) if probe in ('snapshot', 'clock-capture', 'clock-restore') else None,
            'snapshotControl': snapshot_control, 'snapshotRows': snapshot_rows if probe == 'snapshot' else None,
            'snapshotExecution': snapshot_execution if probe == 'snapshot' else None,
            'snapshotArtifacts': snapshot_artifacts if probe == 'snapshot' else None, 'snapshotErrors': snapshot_errors if probe == 'snapshot' else None,
            'snapshotExpectedFault': snapshot_fault, 'snapshotExpectedFaultDetected': bool(snapshot_fault and snapshot_fault in output),
            'snapshotSourceSha256': sha(own / 'arm_snapshot.c') if probe == 'snapshot' else None,
            'snapshotTimerClockReplacements': [{k:str(v) for k,v in item.items()} for item in snapshot_replacements],
            'snapshotSupportSha256': {str(own/name):sha(own/name) for name in
                ('ptimer_core.h','ptimer_core.inc','ptimer_snapshot.h','ptimer_snapshot.inc',
                 'ptimer_snapshot_wire.c','arm_dwt_clock.h','arm_dwt_clock.c')} if probe=='snapshot' else {},
            'snapshotHeaderSha256': sha(own / 'arm_snapshot.h') if probe == 'snapshot' else None,
            'snapshotContextHeaderSha256': sha(own / 'arm_snapshot_internal.h') if probe == 'snapshot' else None,
            'snapshotEnvelopeSourceSha256': sha(own / 'arm_snapshot_envelope.c') if probe == 'snapshot' else None,
            'snapshotEnvelopeCases': int(envelope_marker[1]) if probe == 'snapshot' and envelope_marker else 0,
            'snapshotEnvelopeLater': envelope_later if probe == 'snapshot' else None,
            'snapshotControllerCases': int(controller_marker[1]) if probe == 'snapshot' and controller_marker else 0,
            'snapshotControllerOracle': controller_oracle,
            'snapshotCpuCases': int(cpu_marker[1]) if probe == 'snapshot' and cpu_marker else 0,
            'snapshotCpuOracle': cpu_oracle,
            'snapshotCpuSourceSha256': sha(own / 'arm_snapshot_cpu.c') if probe == 'snapshot' else None,
            'snapshotCpuHeaderSha256': sha(own / 'arm_snapshot_cpu.h') if probe == 'snapshot' else None,
            'snapshotClockFixtureSha256': sha(Path(__file__).with_name('tcg-snapshot-clocks-test.inc')) if probe == 'snapshot' else None,
            'snapshotCpuFixtureSha256': sha(Path(__file__).with_name('tcg-snapshot-cpu-test.inc')) if probe == 'snapshot' else None,
            'snapshotCpuOracleSha256': sha(Path(__file__).with_name('snapshot_cpu_oracle.py')) if probe == 'snapshot' else None,
            'snapshotControllerSourceSha256': sha(own / 'arm_snapshot_controllers.c') if probe == 'snapshot' else None,
            'snapshotControllerHeaderSha256': sha(own / 'arm_snapshot_controllers.h') if probe == 'snapshot' else None,
            'snapshotControllerFixtureSha256': sha(Path(__file__).with_name('tcg-snapshot-controllers-test.inc')) if probe == 'snapshot' else None,
            'snapshotControllerOracleSha256': sha(Path(__file__).with_name('snapshot_controller_oracle.py')) if probe == 'snapshot' else None,
            'atomicControl': atomic_control, 'atomicRows': atomic_rows if probe == 'atomic' else None,
            'invalidateControl': invalidate_control, 'invalidateRows': invalidate_rows if probe == 'invalidate' else None,
            'resetControl': reset_control, 'resetStates': reset_states if probe == 'reset' else None,
            'runControl': run_control, 'runRows': run_rows if probe in ('run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'accountingControl': accounting_control, 'mappingControl': mapping_control, 'hostIoControl': host_io_control,
            'retractionFaultDetected': host_io_control == 'retract-count-unused' and 'delivered<=target&&result.granted<=budget' in output,
            'hostIoEvents': host_io_events if probe in ('host-io', 'mapping', 'run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'builderSha256': sha(Path(__file__)), 'compilerSha256': sha(Path(shutil.which('cc'))),
            'compileCommands': compile_commands, 'linkCommand': link_command,
            'exitGateSourceSha256': sha(own / 'exit_gate.c'), 'exitGateHeaderSha256': sha(own / 'exit_gate.h'),
            'baseAcceptanceSha256': sha(acceptance) if acceptance else None,
            'clock': clock, 'registerOracleMatched': oracle_matches if probe == 'prepared' else passed,
            'registerOracleKind': 'native CPU/global clocks and mode-specific fractional phases' if probe in ('clock-capture', 'clock-restore') else 'native snapshot sections and fixed Thumb/WFI/lockup states' if probe == 'snapshot' else 'closed-form Thumb loop' if probe == 'prepared' else 'translated-code patch' if probe == 'debug' else 'registered core/VFP callbacks and real instructions' if probe == 'registers' else 'real LDREX/STREX and native EXCP_ATOMIC from conservative parallel code generation on one CPU' if probe == 'atomic' else 'backing patches through RAM and alias, ROM, physical offsets and rejected MMIO spans' if probe == 'invalidate' else 'native core and NVIC reset, local counter policy, retained memory/peripheral and IRQ input levels' if probe == 'reset' else 'seven public stop reasons from native ARM execution; explicit native-service status' if probe == 'run' else 'raw instruction count versus controlled native skip and real Thumb/WFI' if probe == 'accounting' else 'RAM remap, direct data, host MMIO and native MemManage faults' if probe == 'mapping' else 'public host callbacks with fixed Thumb access timestamps and exit positions' if probe == 'host-io' else 'breakpoint and read/write watchpoint before-access stops and removal/resume' if probe == 'points' else 'v7-M stacks, privilege and masked IRQ handlers' if probe == 'system' else 'fixed exit/resume/IRQ register states',
            'maximumGranted': int(refill[1]) if refill else None,
            'maximumSlots': int(refill[2]) if refill else None,
            'output': output, 'rows': rows, 'checks': int(clock_marker[1]) if probe in ('clock-capture', 'clock-restore') and clock_marker else int(snapshot_marker[1]) if probe == 'snapshot' and snapshot_marker else int(atomic_marker[1]) if probe == 'atomic' and atomic_marker else int(invalidate_marker[1]) if probe == 'invalidate' and invalidate_marker else int(reset_marker[1]) if probe == 'reset' and reset_marker else int(run_marker[1]) if probe == 'run' and run_marker else int(accounting_marker[1]) if probe == 'accounting' and accounting_marker else int(mapping_marker[1]) if probe == 'mapping' and mapping_marker else int(host_io_marker[1]) if probe == 'host-io' and host_io_marker else int(points_marker[1]) if probe == 'points' and points_marker else int(system_marker[1]) if probe == 'system' and system_marker else int(register_marker[1]) if probe == 'registers' and register_marker else int(debug_marker[1]) if probe == 'debug' and debug_marker else int(owner_marker[1]) if probe == 'owner' and owner_marker else int(marker[3]) if marker else 0,
            'resetSourceSha256': sha(own / 'arm_reset.c') if probe in ('reset', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'resetHeaderSha256': sha(own / 'arm_reset.h') if probe in ('reset', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'resetSystemSourceSha256': sha(own / 'arm_system.c') if probe == 'reset' else None,
            'resetSystemHeaderSha256': sha(own / 'arm_system.h') if probe == 'reset' else None,
            'runSourceSha256': sha(own / 'arm_run.c') if probe in ('run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'runHeaderSha256': sha(own / 'arm_run.h') if probe in ('run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'mappingFaultGlueSha256': sha(own / 'arm_map_fault.inc') if tlb_replacement else None,
            'mappingSourceSha256': sha(own / 'arm_map.c') if probe == 'mapping' else None,
            'mappingHeaderSha256': sha(own / 'arm_map.h') if probe == 'mapping' else None,
            'hostIoSourceSha256': sha(own / 'host_io.c') if probe in ('host-io', 'mapping', 'run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'hostIoHeaderSha256': sha(own / 'host_io.h') if probe in ('host-io', 'mapping', 'run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'cpuApiSha256': sha(own.parent / 'include/lqemu/cpu.h') if probe in ('host-io', 'mapping', 'run', 'reset', 'atomic', 'snapshot', 'clock-capture', 'clock-restore') else None,
            'pointsSourceSha256': sha(own / 'debug_points.c') if probe in ('points', 'run', 'reset') else None,
            'pointsHeaderSha256': sha(own / 'debug_points.h') if probe in ('points', 'run', 'reset') else None,
            'fixtureSha256': sha(fixture), 'primitiveSha256': sha(own / 'prepared_run.c'),
            'headerSha256': sha(own / 'prepared_run.h'), 'executableSha256': sha(exe),
            'irqSourceSha256': sha(own / 'arm_irq.c') if probe in ('owner', 'run', 'reset') else None,
            'irqHeaderSha256': sha(own / 'arm_irq.h') if probe in ('owner', 'run', 'reset') else None,
            'debugSourceSha256': sha(own / 'debug_memory.c') if probe in ('debug', 'invalidate') else None,
            'debugHeaderSha256': sha(own / 'debug_memory.h') if probe in ('debug', 'invalidate') else None,
            'registerSourceSha256': sha(own / 'registers.inc') if replacement else None,
            'registerHeaderSha256': sha(own / 'registers.h') if replacement else None,
            'systemSourceSha256': sha(own / 'arm_system.c') if arm_replacement else None,
            'systemHeaderSha256': sha(own / 'arm_system.h') if arm_replacement else None,
            'systemGlueSha256': sha(own / 'arm_system_gdb.inc') if arm_replacement else None,
            'replacedDispatcher': ({'originalObject': replacement['originalObject'],
                                    'originalObjectSha256': fingerprint[replacement['originalObject']],
                                    'originalSourceSha256': replacement['originalSourceSha256'],
                                    'componentSourceSha256': replacement['componentSourceSha256']} if replacement else None),
            'replacedArmDispatcher': ({'originalObject': arm_replacement['originalObject'],
                                       'originalObjectSha256': fingerprint[arm_replacement['originalObject']],
                                       'originalSourceSha256': arm_replacement['originalSourceSha256'],
                                       'componentSourceSha256': arm_replacement['componentSourceSha256']} if arm_replacement else None),
            'replacedTlbHelper': ({'originalObject': tlb_replacement['originalObject'],
                                  'originalObjectSha256': fingerprint[tlb_replacement['originalObject']],
                                  'originalSourceSha256': tlb_replacement['originalSourceSha256'],
                                  'componentSourceSha256': tlb_replacement['componentSourceSha256']} if tlb_replacement else None),
            'fixtureObjects': {obj.name: sha(obj) for obj in extras + [r['object'] for r in snapshot_replacements] + ([nvic_replacement['object']] if nvic_replacement else []) + ([clock_replacement['object']] if clock_replacement else []) + ([replacement['object']] if replacement else []) + ([arm_replacement['object']] if arm_replacement else []) + ([tlb_replacement['object']] if tlb_replacement else [])},
            'runtimeObjectsSha256': hashlib.sha256(json.dumps(fingerprint, sort_keys=True).encode()).hexdigest(),
            'exeSha256': sha(build / 'qemu-system-arm.exe'), 'dllSha256': sha(build / 'lqemu-arm.dll'),
            'scope': ('native own-clock restore preserving saved own/global displacement, current global/bias and raw count; exact rational and correctly rounded binary64 translation; not aggregate CPU/device load, parallel scheduling, full API, lifecycle or production' if probe == 'clock-restore' else 'controlled foreign-thread exit during a guest MMIO instruction; owner-thread NVIC pulse, real handler and exception return after WFI; not arbitrary-instruction exit latency, complete API, lifecycle or cycle accuracy'
                      if probe == 'owner' else 'non-v8 Cortex-M debug memory preflight, backing-only accesses and live translated-code patch; not the complete CPU API, MMU/security models or lifecycle'
                      if probe == 'debug' else 'checked little-endian GDB register bridge using real callbacks; composed dispatcher component, not production integration or complete CPU API'
                      if probe == 'registers' else 'ARMv7-M Main debug system writes through composed GDB dispatchers; real stack banking, privilege and IRQ masks; not v8/security, production or complete CPU API acceptance'
                      if probe == 'system' else 'native debugger points controlled on CPU owner; real stop/remove/resume; component only, not full API or production lifecycle'
                      if probe == 'points' else 'public LqCpuHost MMIO callback bridge with CPU-local icount timestamps and callback exit; component, not complete API, mapping lifetime or physical cycle accuracy'
                      if probe == 'host-io' else 'ARMv7-M mapped borrowed RAM and host MMIO, native TLB policy, remap and detach; component, not full CPU API, external-user quiescence, production or complete lifecycle'
                      if probe == 'mapping' else 'precise native instruction counter delta separated from decrementer time; controlled skip during real guest MMIO, not automatic wait discovery, hardware retirement, full API or production integration'
                      if probe == 'accounting' else 'ARMv7-M public stop result composition over prepared native slices, with raw services retained; not full LqCpuEngine, native atomic completion, production or lifecycle'
                      if probe == 'run' else 'ARMv7-M owner core/NVIC/SysTick/DWT reset and API-local cycle semantics; component, not whole-board reset, complete CPU API, production, lifecycle or physical timing acceptance'
                      if probe == 'reset' else 'explicit ARM physical code invalidation after caller-owned backing writes; component, not dirty tracking, full API, production or lifecycle'
                      if probe == 'invalidate' else 'real native atomic fallback completion in one CPU with conservative CF_PARALLEL code generation; not parallel-vCPU scheduling, full API, production or lifecycle'
                      if probe == 'atomic' else 'native ARMv7-M snapshot-v2 with CPU/common, ARM, NVIC, SysTick, DWT and exact CPU/global clock record; real execution and trusted internal diagnostic roundtrips and nonmutating envelope preflight; controller payload decoding and translated timestamp plan; Cortex-M4 CPU grammar decoding with owned copies; joined CPU/controller/clock state and native IRQ consistency; service classification without execution; causal timestamps, native interval shapes and fractional Core-ps deadline planning; not complete service policy or timer application, public load, production, complete CPU API or lifecycle'
                      if probe == 'snapshot' else 'exact native CPU/global clock capture, composed icount component; real rate/fraction and WFI/lockup gaps, clock wire roundtrips; not clock restore, full API or production'
                      if probe in ('clock-capture', 'clock-restore') else 'prepared TCG slice primitive with real Thumb register/PC oracle, MMIO mid-slice accounting and WFI; isolated component executable, not the complete LqCpuEngine backend, LqCpuHost MMIO timestamps, lifecycle or physical cycle accuracy')}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--clock', choices=['legacy', 'rational'], default='legacy')
    parser.add_argument('--acceptance', type=Path, help='bind the unchanged linked runtime to a previously accepted producer')
    parser.add_argument('--probe', choices=['prepared', 'owner', 'debug', 'registers', 'system', 'points', 'host-io', 'mapping', 'accounting', 'run', 'reset', 'invalidate', 'atomic', 'snapshot', 'clock-capture', 'clock-restore'], default='prepared')
    parser.add_argument('--inventory', type=Path, help='accepted base inventory required by the composed register dispatcher')
    parser.add_argument('--owner-control', choices=['normal', 'no-exit', 'no-irq'], default='normal')
    parser.add_argument('--debug-control', choices=['normal', 'read-bypass', 'write-bypass', 'no-invalidation'], default='normal')
    parser.add_argument('--register-control', choices=['normal', 'drop-write', 'truncate64', 'pretend-system-write'], default='normal')
    parser.add_argument('--system-control', choices=['normal', 'reference', 'no-hflags', 'no-stack', 'no-mask'], default='normal')
    parser.add_argument('--points-control', choices=['normal', 'drop-breakpoint', 'drop-write', 'drop-read'], default='normal')
    parser.add_argument('--host-io-control', choices=['normal', 'cycle-shift', 'no-exit', 'wrong-base', 'retract', 'retract-count-unused'], default='normal')
    parser.add_argument('--mapping-control', choices=['normal', 'widen-read', 'widen-exec', 'no-detach'], default='normal')
    parser.add_argument('--accounting-control', choices=['normal', 'count-skips', 'drop-count'], default='normal')
    parser.add_argument('--run-control', choices=['normal', 'step-as-breakpoint', 'sleep-as-budget', 'lockup-as-sleep', 'ignore-request'], default='normal')
    parser.add_argument('--reset-control', choices=['normal', 'erase-system-counter', 'lose-level', 'stale-hit', 'keep-budget', 'skip-systick'], default='normal')
    parser.add_argument('--invalidate-control', choices=['normal', 'drop', 'guest-address'], default='normal')
    parser.add_argument('--atomic-control', choices=['normal', 'drop-step', 'ignore-exit', 'drop-accounting', 'outside-exclusive'], default='normal')
    parser.add_argument('--snapshot-control', choices=['normal', 'cycles', 'omit-nvic', 'partial-write', 'envelope-magic', 'envelope-clock', 'envelope-output', 'controller-nvic', 'controller-clock', 'controller-overflow', 'controller-unshifted', 'cpu-pc', 'cpu-rnr', 'cpu-unknown', 'cpu-copy', 'clock-own', 'clock-mode'], default='normal')
    parser.add_argument('--clock-control', choices=['normal', 'global-as-own', 'drop-fraction', 'error-output', 'wire-own', 'wire-fraction', 'wire-output'], default='normal')
    parser.add_argument('--restore-control', choices=['normal', 'drop-apply', 'drop-phase', 'foreign', 'output'], default='normal')
    parser.add_argument('--state-control', choices=['normal', 'irq-line', 'slot', 'service', 'output'], default='normal')
    parser.add_argument('--temporal-control', choices=['normal', 'causal', 'interval', 'fraction', 'output'], default='normal')
    args = parser.parse_args()
    result = test(args.build.resolve(), args.clock, args.acceptance, args.probe, args.owner_control, args.debug_control, args.inventory, args.register_control, args.system_control, args.points_control, args.host_io_control, args.mapping_control, args.accounting_control, args.run_control, args.reset_control, args.invalidate_control, args.atomic_control, args.snapshot_control, args.clock_control, args.restore_control, args.state_control, args.temporal_control)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    raise SystemExit(0 if result['passed'] else 1)
