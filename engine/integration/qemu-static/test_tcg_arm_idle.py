#!/usr/bin/env python3
"""Exercise real Thumb firmware and Core queue slices on the Core event queue.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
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


def test(build, clock, acceptance, inventory, control='normal'):
    root = Path(__file__).resolve().parents[3]
    own = root / 'engine/cpu/tcg'
    fixture = Path(__file__).with_name('tcg-arm-idle-test.c')
    accepted = json.loads(acceptance.read_text())
    identity = {name: sha(build / name) for name in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    if not accepted['passed'] or sha(inventory) != accepted['inventorySha256'] or any(
            identity[name] != accepted[key] for name, key in
            [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]):
        raise ValueError('producer or inventory differs from accepted base')
    objects = shlex.split((build / 'lqemu.rsp').read_text())
    fingerprint = {obj: sha(build / obj) for obj in objects}
    recorded = json.loads(inventory.read_text())['sources']['hw/core/ptimer.c']
    if len(recorded['objects']) != 1 or objects.count(recorded['objects'][0]) != 1:
        raise ValueError('native ptimer object must be unique')
    entries = json.loads((build / 'compile_commands.json').read_text())
    native = next(e for e in entries if e.get('output', '').replace('\\', '/') == recorded['objects'][0])
    original = (Path(native['directory']) / native['file']).resolve()
    if sha(original) != recorded['sha256']:
        raise ValueError('native ptimer source differs from inventory')
    label = 'lqemu-tcg-arm-idle-' + control + '-' + clock
    component = build / (label + '-native.c')
    includes = ['qemu/osdep.h', 'hw/ptimer.h', 'migration/vmstate.h',
                'qemu/host-utils.h', 'exec/replay-core.h', 'sysemu/cpu-timers.h',
                'sysemu/qtest.h', 'block/aio.h', 'hw/clock.h', 'qemu/main-loop.h', 'ptimer_core.h']
    prefix = ''.join('#include "' + h + '"\n' for h in includes)
    prefix += 'static int64_t lq_ptimer_core_clock(ptimer_state *, QEMUClockType);\n'
    prefix += 'static void lq_ptimer_core_mod(ptimer_state *, int64_t);\n'
    prefix += 'static void lq_ptimer_core_del(ptimer_state *);\n'
    prefix += 'static void lq_ptimer_core_free(ptimer_state *);\n'
    macros = {'qemu_clock_get_ns(id)': 'lq_ptimer_core_clock(s,id)',
              'timer_mod(timer,expires)': 'lq_ptimer_core_mod(s,expires)',
              'timer_del(timer)': 'lq_ptimer_core_del(s)',
              'timer_free(timer)': 'lq_ptimer_core_free(s)',
              'vmstate_ptimer': 'lq_retained_vmstate_ptimer'}
    prefix += ''.join('#define ' + k + ' ' + v + '\n' for k,v in macros.items())
    prefix += '#include "' + original.as_posix() + '"\n'
    prefix += ''.join('#undef ' + k.split('(')[0] + '\n' for k in macros)
    if control == 'duplicate-native':
        prefix += 'static void probe_native_del(QEMUTimer *t) { (void)t; }\n'
        prefix += '#define timer_del(t) probe_native_del(t)\n'
    component.write_text(prefix + '#include "' + (own / 'ptimer_core.inc').as_posix() + '"\n')
    cpu_entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/target/arm/cpu.c'))
    compiled, commands = [], []
    for source, entry, suffix in [(fixture, cpu_entry, '-probe'), (component, native, '-native'), (root / 'engine/core/src/events.c', cpu_entry, '-events'), (own / 'arm_systick.c', cpu_entry, '-systick'), (own / 'prepared_run.c', cpu_entry, '-prepared'), (own / 'host_io.c', cpu_entry, '-hostio'), (own / 'exit_gate.c', cpu_entry, '-exit-gate'), (own / 'arm_run.c', cpu_entry, '-run'), (own / 'arm_events.c', cpu_entry, '-arm-events'), (own / 'arm_idle.c', cpu_entry, '-arm-idle')]:
        obj = build / (label + suffix + '.obj')
        command = list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1] = ['-I' + str(root / 'engine/core/include'), '-I' + str(own)]
        for flag, value in [('-c', str(source)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=entry['directory'], check=True)
        compiled.append(obj)
        commands.append(command)
    clock_record = json.loads(inventory.read_text())['sources']['accel/tcg/icount-common.c']
    if len(clock_record['objects'])!=1 or objects.count(clock_record['objects'][0])!=1:
        raise ValueError('native clock object must be unique')
    clock_entry = next(e for e in entries if e.get('output','').replace('\\','/')==clock_record['objects'][0])
    clock_original = (Path(clock_entry['directory'])/clock_entry['file']).resolve()
    if sha(clock_original)!=clock_record['sha256']: raise ValueError('native clock source differs')
    clock_component = build / (label+'-clock.c')
    clock_component.write_text('#include "'+clock_original.as_posix()+'"\n#include "'+(own/'clock_capture.inc').as_posix()+'"\n#include "'+(own/'clock_idle.inc').as_posix()+'"\n')
    clock_obj = build / (label+'-clock.obj')
    command = list(clock_entry.get('arguments') or shlex.split(clock_entry['command']))
    command[1:1] = ['-I'+str(root/'engine/core/include'),'-I'+str(own)]
    for flag,value in [('-c',str(clock_component)),('-o',str(clock_obj)),('-MF',str(clock_obj)+'.d'),('-MQ',str(clock_obj))]:
        if flag in command: command[command.index(flag)+1]=value
    subprocess.run(command,cwd=clock_entry['directory'],check=True)
    compiled.append(clock_obj);commands.append(command)
    objects[objects.index(clock_record['objects'][0])]=str(clock_obj)
    main = [obj for obj in objects if obj.endswith('system_main.c.obj')]
    if len(main) != 1:
        raise ValueError('main object not unique')
    objects[objects.index(main[0])] = str(compiled[0])
    objects[objects.index(recorded['objects'][0])] = str(compiled[1])
    objects.extend(str(obj) for obj in compiled[2:-1])
    rsp = build / (label + '.rsp')
    rsp.write_text(' '.join(shlex.quote(obj) for obj in objects))
    target = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',
                       (build / 'build.ninja').read_text(), re.M)
    flags = re.search(r'^ LINK_ARGS = (.+)$', target[1], re.M)[1]
    exe = build / (label + '.exe')
    link = ['cc', '-m64', '@' + str(rsp), *shlex.split(flags), '-Wl,--wrap=tcg_cpu_exec',
            '-Wl,--wrap=lq_tcg_clock_idle',
            '-o', str(exe)]
    subprocess.run(link, cwd=build, check=True)
    command = [str(exe), '-M', 'stm32f405-simul', '-S', '-nodefaults', '-display', 'none',
               '-monitor', 'none', '-serial', 'null', '-icount', 'shift=0,align=off,sleep=off']
    timed_out = False
    try:
        run = subprocess.run(command, cwd=build, capture_output=True, text=True, timeout=30,
                             env=dict(os.environ, LASECSIMUL_LQEMU_CLOCK=clock,
                                      LQEMU_TCG_PTIMER_CONTROL=control))
    except subprocess.TimeoutExpired as error:
        def decoded(value):
            return value.decode(errors='replace') if isinstance(value, bytes) else value or ''
        run = subprocess.CompletedProcess(command, -1, decoded(error.stdout), decoded(error.stderr))
        timed_out = True
    output = run.stdout + run.stderr
    print(output[:16000])
    marker = re.search(r'TCG ARM idle: checks=(\d+) guest=32 notify=1',output)
    rows = [list(map(int,row)) for row in re.findall(r'TCG ARM idle timer: at=(\d+) boundary=(\d+) cycles=(\d+) guest=(\d+)',output)]
    from arm_idle_oracle import oracle
    expected, state, expected_mmio = oracle()
    mmio = [list(map(int,row)) for row in re.findall(r'TCG ARM idle mmio: cycle=(\d+) guest=(\d+)',output)]
    observed = re.search(r'TCG ARM idle state: guest=(\d+) idle=(\d+) elapsed=(\d+) handlers=(\d+) loops=(\d+) pc=(\d+) exception=(\d+) timers=(\d+) sleeps=(\d+)',output)
    state_ok = bool(observed and list(map(int,observed.groups()))==state)
    fault = ('lq_clock_compare(&sample.own,&clock_model)==0' if clock=='rational' else
             'sample.legacy_own_ns*1000.0==clock_model.now_ps && !clock_model.phase') if control not in ('normal', 'next') else None
    if control=='overjump': fault='lq_tcg_arm_idle_events(&runner,&queue,&clock_model,16,&idle)==0'
    if any(sha(build / obj) != digest for obj, digest in fingerprint.items()) or any(
            sha(build / name) != digest for name, digest in identity.items()):
        raise ValueError('accepted runtime changed during component test')
    guards = 'TCG ARM idle guards: refusal=3 limit=1 stop=1 counter=1 time=1' in output
    return dict(passed=run.returncode == 0 and bool(marker) and rows == expected and guards and state_ok and mmio==expected_mmio,
                returncode=run.returncode, timedOut=timed_out, clock=clock, control=control,
                expectedFault=fault, expectedFaultDetected=bool(fault and fault in output),
                checks=int(marker[1]) if marker else 0, rows=rows, expectedRows=expected, expectedState=state, stateMatched=state_ok,
                mmio=mmio, expectedMmio=expected_mmio, output=output,
                command=command, compileCommands=commands, linkCommand=link,
                builderSha256=sha(Path(__file__)), compilerSha256=sha(Path(shutil.which('cc'))),
                baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                exeSha256=identity['qemu-system-arm.exe'], dllSha256=identity['lqemu-arm.dll'],
                executableSha256=sha(exe), fixtureSha256=sha(fixture),
                glueSha256=sha(own / 'ptimer_core.inc'), headerSha256=sha(own / 'ptimer_core.h'),
                componentSourceSha256=sha(component), originalSourceSha256=sha(original),
                originalObject=recorded['objects'][0], originalObjectSha256=fingerprint[recorded['objects'][0]],
                fixtureObjects={obj.name: sha(obj) for obj in compiled},
                runtimeObjectsSha256=hashlib.sha256(json.dumps(fingerprint, sort_keys=True).encode()).hexdigest(),
                coreEventsSha256=sha(root / 'engine/core/src/events.c'),
                coreHeaderSha256=sha(root / 'engine/core/include/lqemu/events.h'),
                systickSourceSha256=sha(own / 'arm_systick.c'),
                systickHeaderSha256=sha(own / 'arm_systick.h'),
                eventSourceSha256=sha(own / 'arm_events.c'), eventHeaderSha256=sha(own / 'arm_events.h'),
                clockGlueSha256=sha(own / 'clock_capture.inc'), clockHeaderSha256=sha(own / 'clock_capture.h'),
                clockComponentSha256=sha(clock_component), clockOriginalSha256=sha(clock_original),
                clockOriginalObject=clock_record['objects'][0],
                clockOriginalObjectSha256=fingerprint[clock_record['objects'][0]],
                ownSourceBindings={str(p.relative_to(root)).replace('\\', '/'): sha(p) for p in [
                    own / name for name in ['arm_events.c', 'arm_events.h', 'event_budget.h', 'exit_gate.c', 'exit_gate.h', 'arm_run.c', 'arm_run.h',
                                            'host_io.c', 'host_io.h', 'prepared_run.c', 'prepared_run.h',
                                            'arm_systick.c', 'arm_systick.h', 'ptimer_core.inc', 'ptimer_core.h',
                                            'clock_capture.inc', 'clock_capture.h', 'clock_idle.inc', 'clock_idle.h', 'arm_idle.c', 'arm_idle.h']] + [
                    root / 'engine/cpu/include/lqemu/cpu.h', root / 'engine/core/include/lqemu/events.h',
                    root / 'engine/core/include/lqemu/time.h', root / 'engine/core/src/events.c']},
                idleOracleSha256=sha(Path(__file__).with_name('arm_idle_oracle.py')),
                scope='Real Thumb WFI, native idle clock join without retired instructions, Core SysTick wake and IRQ handlers; '
                      'instruction-atomic icount model, not physical cycles, complete Core integration, full load or speed acceptance')



if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--acceptance', type=Path, required=True)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--clock', choices=['legacy', 'rational'], default='legacy')
    parser.add_argument('--control', choices=['normal', 'drop-native', 'overjump', 'next'], default='normal')
    args = parser.parse_args()
    if args.control == 'next' and args.clock != 'rational':parser.error('next requires --clock rational')
    result = test(args.build.resolve(), args.clock, args.acceptance, args.inventory, args.control)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    raise SystemExit(0 if result['passed'] else 1)
