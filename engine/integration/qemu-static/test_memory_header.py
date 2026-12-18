#!/usr/bin/env python3
"""Measure memory-header contracts against the complete current MCU runtime.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import subprocess

sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    source = Path(__file__).with_name('memory-header-test.c').resolve()
    entry = next(e for e in json.loads((build/'compile_commands.json').read_text())
                 if e['file'].replace('\\', '/').endswith('/system/memory.c'))
    command = entry.get('arguments') or shlex.split(entry['command'])
    obj = build/'lqemu-memory-header-test.obj'
    for flag, value in [('-c', str(source)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
        if flag in command: command[command.index(flag)+1] = value
    subprocess.run(command, cwd=entry['directory'], check=True)
    objects = shlex.split((build/'lqemu.rsp').read_text())
    main = [name for name in objects if name.endswith('system_main.c.obj')]
    if len(main) != 1: raise ValueError('main object not unique')
    fingerprint = [(name, sha(build/name)) for name in objects if name != main[0]]
    objects[objects.index(main[0])] = str(obj)
    rsp = build/'lqemu-memory-header-test.rsp'
    rsp.write_text(' '.join(shlex.quote(name) for name in objects))
    ninja = (build/'build.ninja').read_text()
    target = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)', ninja, re.M)
    flags = re.search(r'^ LINK_ARGS = (.+)$', target[1], re.M)[1]
    exe = build/'lqemu-memory-header-test.exe'
    subprocess.run(['cc', '-m64', '@'+str(rsp), *shlex.split(flags), '-o', str(exe)], cwd=build, check=True)
    run = subprocess.run([str(exe), '-M', 'stm32f405-simul', '-S', '-nodefaults', '-display', 'none',
                          '-monitor', 'none', '-serial', 'null'], cwd=build, capture_output=True, text=True, timeout=60)
    output = run.stdout+run.stderr
    print(output)
    match = re.search(r'memory header contracts: (\d+) checks digest=([0-9a-f]{16})', output)
    layout = re.search(r'memory header layout: (\{[^\n]+\})', output)
    root = (Path(entry['directory'])/entry['file']).resolve().parents[1]
    headers = {name: sha(root/name) for name in ['include/exec/memory.h', 'include/exec/address-spaces.h',
               'include/exec/memory-internal.h', 'include/exec/memory_ldst.h.inc',
               'include/exec/memory_ldst_phys.h.inc', 'include/exec/memory_ldst_cached.h.inc']}
    result = {'passed': run.returncode == 0 and bool(match) and bool(layout), 'returncode': run.returncode,
              'checks': int(match[1]) if match else 0, 'digest': match[2] if match else None,
              'layout': json.loads(layout[1]) if layout else None, 'headers': headers, 'output': output,
              'fixtureSha256': sha(source), 'fixtureObjectSha256': sha(obj), 'executableSha256': sha(exe),
              'dllSha256': sha(build/'lqemu-arm.dll'), 'exeSha256': sha(build/'qemu-system-arm.exe'),
              'runtimeObjectsSha256': hashlib.sha256(json.dumps(fingerprint, sort_keys=True).encode()).hexdigest(),
              'scope': 'memory public declarations/inline API with current complete runtime; not distribution or full device acceptance'}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    raise SystemExit(0 if result['passed'] else 1)
