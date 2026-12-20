#!/usr/bin/env python3
"""Exercise native ptimer phase translation after VMState restore.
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
    fixture = Path(__file__).with_name('tcg-ptimer-rebase-test.c')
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
    label = 'lqemu-tcg-ptimer-' + control + '-' + clock
    component = build / (label + '-native.c')
    component.write_text('#include "' + original.as_posix() + '"\n#include "' +
                         (own / 'ptimer_rebase.inc').as_posix() + '"\n')
    cpu_entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/target/arm/cpu.c'))
    compiled, commands = [], []
    for source, entry, suffix in [(fixture, cpu_entry, '-probe'), (component, native, '-native')]:
        obj = build / (label + suffix + '.obj')
        command = list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1] = ['-I' + str(own)]
        for flag, value in [('-c', str(source)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=entry['directory'], check=True)
        compiled.append(obj)
        commands.append(command)
    main = [obj for obj in objects if obj.endswith('system_main.c.obj')]
    if len(main) != 1:
        raise ValueError('main object not unique')
    objects[objects.index(main[0])] = str(compiled[0])
    objects[objects.index(recorded['objects'][0])] = str(compiled[1])
    rsp = build / (label + '.rsp')
    rsp.write_text(' '.join(shlex.quote(obj) for obj in objects))
    target = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',
                       (build / 'build.ninja').read_text(), re.M)
    flags = re.search(r'^ LINK_ARGS = (.+)$', target[1], re.M)[1]
    exe = build / (label + '.exe')
    link = ['cc', '-m64', '@' + str(rsp), *shlex.split(flags), '-Wl,--wrap=tcg_cpu_exec',
            '-Wl,--wrap=cpus_get_virtual_clock',
            '-Wl,--wrap=lq_tcg_ptimer_rebase', '-o', str(exe)]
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
    marker = re.search(r'TCG ptimer rebase: checks=(\d+) modes=4 overflow=3 clock_unchanged=1', output)
    rows = [list(map(int, row)) for row in re.findall(
        r'TCG ptimer row: mode=(\d+) shift=57 remaining=(\d+) count=(\d+) callback=1 fraction=(\d+)', output)]
    expected = [[0, 67, 6, 0], [1, 2232, 6, 1431655765], [2, 67, 7, 0], [3, 67, 6, 0]]
    fault = {'drop': 'ptimer_get_count(s)==count && !callbacks',
             'shift-one': '(int64_t)ldq_be_p(translated->data+i)==(int64_t)ldq_be_p(saved->data+i)+57'}.get(control)
    if any(sha(build / obj) != digest for obj, digest in fingerprint.items()) or any(
            sha(build / name) != digest for name, digest in identity.items()):
        raise ValueError('accepted runtime changed during component test')
    return dict(passed=run.returncode == 0 and bool(marker) and rows == expected,
                returncode=run.returncode, timedOut=timed_out, clock=clock, control=control,
                expectedFault=fault, expectedFaultDetected=bool(fault and fault in output),
                checks=int(marker[1]) if marker else 0, rows=rows, expectedRows=expected, output=output,
                command=command, compileCommands=commands, linkCommand=link,
                builderSha256=sha(Path(__file__)), compilerSha256=sha(Path(shutil.which('cc'))),
                baseAcceptanceSha256=sha(acceptance), inventorySha256=sha(inventory),
                exeSha256=identity['qemu-system-arm.exe'], dllSha256=identity['lqemu-arm.dll'],
                executableSha256=sha(exe), fixtureSha256=sha(fixture),
                glueSha256=sha(own / 'ptimer_rebase.inc'), headerSha256=sha(own / 'ptimer_rebase.h'),
                componentSourceSha256=sha(component), originalSourceSha256=sha(original),
                originalObject=recorded['objects'][0], originalObjectSha256=fingerprint[recorded['objects'][0]],
                fixtureObjects={obj.name: sha(obj) for obj in compiled},
                runtimeObjectsSha256=hashlib.sha256(json.dumps(fingerprint, sort_keys=True).encode()).hexdigest(),
                scope='native ptimer and timer queue with controlled virtual clock source, '
                      'phase translation after trusted internal VMState roundtrip; '
                      'not public CPU save/load, untrusted snapshot validation, DWT/NVIC restore, '
                      'complete CPU API, production integration or speed acceptance')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--acceptance', type=Path, required=True)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--clock', choices=['legacy', 'rational'], default='legacy')
    parser.add_argument('--control', choices=['normal', 'drop', 'shift-one'], default='normal')
    args = parser.parse_args()
    result = test(args.build.resolve(), args.clock, args.acceptance, args.inventory, args.control)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    raise SystemExit(0 if result['passed'] else 1)
