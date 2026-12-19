#!/usr/bin/env python3
"""Link a real Thumb slice probe without replacing the accepted EXE or DLL.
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


def test(build, clock, acceptance=None):
    root = Path(__file__).resolve().parents[3]
    own = root / 'engine/cpu/tcg'
    fixture = Path(__file__).with_name('tcg-prepared-run-test.c')
    identity = {name: sha(build / name) for name in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    if acceptance:
        accepted = json.loads(acceptance.read_text())
        if not accepted['passed'] or any(identity[name] != accepted[key] for name, key in
                [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]):
            raise ValueError('component runtime differs from the supplied accepted producer')
    entries = json.loads((build / 'compile_commands.json').read_text())
    entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/target/arm/cpu.c'))
    extras, compile_commands = [], []
    for source, name in [(fixture, 'probe'), (own / 'prepared_run.c', 'slice')]:
        command = list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1] = ['-I' + str(own)]
        obj = build / ('lqemu-tcg-prepared-' + clock + '-' + name + '.obj')
        for flag, value in [('-c', str(source)), ('-o', str(obj)),
                            ('-MF', str(obj) + '.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag) + 1] = value
        subprocess.run(command, cwd=entry['directory'], check=True)
        compile_commands.append(command)
        extras.append(obj)
    objects = shlex.split((build / 'lqemu.rsp').read_text())
    main = [obj for obj in objects if obj.endswith('system_main.c.obj')]
    if len(main) != 1:
        raise ValueError('main object not unique')
    fingerprint = {obj: sha(build / obj) for obj in objects if obj != main[0]}
    objects[objects.index(main[0])] = str(extras[0])
    objects.append(str(extras[1]))
    rsp = build / ('lqemu-tcg-prepared-' + clock + '-test.rsp')
    rsp.write_text(' '.join(shlex.quote(obj) for obj in objects))
    target = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)',
                       (build / 'build.ninja').read_text(), re.M)
    flags = re.search(r'^ LINK_ARGS = (.+)$', target[1], re.M)[1]
    exe = build / ('lqemu-tcg-prepared-' + clock + '-test.exe')
    link_command = ['cc', '-m64', '@' + str(rsp), *shlex.split(flags),
                    '-Wl,--wrap=tcg_cpu_exec', '-o', str(exe)]
    subprocess.run(link_command, cwd=build, check=True)
    command = [str(exe), '-M', 'stm32f405-simul', '-S', '-nodefaults',
               '-display', 'none', '-monitor', 'none', '-serial', 'null',
               '-icount', 'shift=0,align=off,sleep=off']
    run = subprocess.run(command, cwd=build, capture_output=True, text=True, timeout=30,
                         env=dict(os.environ, LASECSIMUL_LQEMU_CLOCK=clock))
    output = run.stdout + run.stderr
    print(output)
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
    if any(sha(build / obj) != digest for obj, digest in fingerprint.items()) or any(sha(build / name) != digest for name, digest in identity.items()):
        raise ValueError('accepted runtime changed while executing the component probe')
    return {'passed': passed, 'returncode': run.returncode, 'command': command,
            'builderSha256': sha(Path(__file__)), 'compilerSha256': sha(Path(shutil.which('cc'))),
            'compileCommands': compile_commands, 'linkCommand': link_command,
            'baseAcceptanceSha256': sha(acceptance) if acceptance else None,
            'clock': clock, 'registerOracleMatched': oracle_matches,
            'maximumGranted': int(refill[1]) if refill else None,
            'maximumSlots': int(refill[2]) if refill else None,
            'output': output, 'rows': rows, 'checks': int(marker[3]) if marker else 0,
            'fixtureSha256': sha(fixture), 'primitiveSha256': sha(own / 'prepared_run.c'),
            'headerSha256': sha(own / 'prepared_run.h'), 'executableSha256': sha(exe),
            'fixtureObjects': {obj.name: sha(obj) for obj in extras},
            'runtimeObjectsSha256': hashlib.sha256(json.dumps(fingerprint, sort_keys=True).encode()).hexdigest(),
            'exeSha256': sha(build / 'qemu-system-arm.exe'), 'dllSha256': sha(build / 'lqemu-arm.dll'),
            'scope': 'prepared TCG slice primitive with real Thumb register/PC oracle, MMIO mid-slice accounting and WFI; isolated component executable, not the complete LqCpuEngine backend, LqCpuHost MMIO timestamps, lifecycle or physical cycle accuracy'}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--clock', choices=['legacy', 'rational'], default='legacy')
    parser.add_argument('--acceptance', type=Path, help='bind the unchanged linked runtime to a previously accepted producer')
    args = parser.parse_args()
    result = test(args.build.resolve(), args.clock, args.acceptance)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    raise SystemExit(0 if result['passed'] else 1)
