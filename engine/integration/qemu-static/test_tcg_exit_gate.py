"""Real CPU exit-gate drain and negative controls, without replacing production.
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

ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build', 'dist', 'acceptance', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--control', choices=['normal', 'early-close', 'accept-closed'], default='normal')
    args = parser.parse_args()
    base, dist = args.build.resolve(), args.dist.resolve()
    accepted = json.loads(args.acceptance.read_text())
    identities = {n: sha(base/n) for n in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    if (not accepted['passed'] or identities['qemu-system-arm.exe'] != accepted['exeSha256'] or
            identities['lqemu-arm.dll'] != accepted['dllSha256']):
        raise ValueError('accepted producer differs')
    objects = shlex.split((base/'lqemu.rsp').read_text())
    fingerprint = {name: sha(base/name) for name in objects}
    entries = json.loads((base/'compile_commands.json').read_text())
    entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/target/arm/cpu.c'))
    dist.mkdir(parents=True, exist_ok=False)
    own = ROOT/'engine/cpu/tcg'
    gate = own/'exit_gate.c'
    if args.control != 'normal':
        text = gate.read_text()
        before, after = ('return !(state & ACTIVE);', 'return true;') if args.control == 'early-close' else (
            'if ((state & CLOSED) || (state & ACTIVE) == ACTIVE)', 'if ((state & ACTIVE) == ACTIVE)')
        if text.count(before) != 1:
            raise ValueError('control anchor not unique')
        gate = dist/'gate-control.c';gate.write_text(text.replace(before, after, 1))
    units = [Path(__file__).with_name('tcg-exit-gate-test.c'), own/'prepared_run.c',
             own/'host_io.c', own/'arm_run.c', gate]
    inputs = {p: p.read_bytes() for p in units + [own/'exit_gate.h', own/'arm_run.h',
                                                own/'host_io.h', own/'prepared_run.h', Path(__file__)]}
    compiled, commands = [], []
    for i, source in enumerate(units):
        obj = dist/f'part-{i}.obj'
        command = list(entry.get('arguments') or shlex.split(entry['command']))
        command[1:1] = ['-I'+str(ROOT/'engine/cpu/include'), '-I'+str(own)]
        for flag, value in [('-c', str(source)), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
            if flag in command:
                command[command.index(flag)+1] = value
        subprocess.run(command, cwd=entry['directory'], check=True)
        compiled.append(obj);commands.append(command)
    main_obj = [name for name in objects if name.endswith('system_main.c.obj')]
    if len(main_obj) != 1:
        raise ValueError('main object not unique')
    objects[objects.index(main_obj[0])] = str(compiled[0])
    objects += [str(p) for p in compiled[1:]]
    rsp = dist/'probe.rsp';rsp.write_text(' '.join(shlex.quote(p) for p in objects))
    block = re.search(r'^build qemu-system-arm\.exe: [^\n]+\n((?: [^\n]*\n)*)', (base/'build.ninja').read_text(), re.M)
    flags = shlex.split(re.search(r'^ LINK_ARGS = (.+)$', block[1], re.M)[1])
    exe = dist/'gate-test.exe'
    link = ['cc', '-m64', '@'+str(rsp), *flags, '-Wl,--wrap=tcg_cpu_exec',
            '-Wl,--wrap=lq_tcg_request_exit', '-o', str(exe)]
    subprocess.run(link, cwd=base, check=True)
    for path in base.glob('*.dll'):
        shutil.copy2(path, dist/path.name)
    runs = []
    for clock in ('legacy', 'rational'):
        command = [str(exe), '-M', 'stm32f405-simul', '-S', '-nodefaults', '-display', 'none',
                   '-accel', 'tcg,thread=single', '-icount', 'shift=0,sleep=off',
                   '-monitor', 'none', '-serial', 'null']
        run = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=30,
                             env=dict(os.environ, LASECSIMUL_LQEMU_CLOCK=clock))
        output = run.stdout + run.stderr
        marker = re.search(r'Exit gate: checks=(\d+) guest=2 raw=2 late=10000 foreign=refused drained=1 replacement=isolated', output)
        fault = '!lq_tcg_exit_gate_close(&runner.exit_gate)' if args.control == 'early-close' else '!lq_tcg_arm_runner_request_exit(&runner)'
        ok = (run.returncode == 0 and bool(marker)) if args.control == 'normal' else run.returncode != 0 and fault in output
        runs.append(dict(clock=clock, passed=ok, returncode=run.returncode, output=output, command=command,
                         checks=int(marker[1]) if marker else 0, expectedFault=fault if args.control != 'normal' else None))
        print(clock, args.control, 'passed' if ok else 'FAILED', output[-1000:], flush=True)
    if any(sha(base/n) != h for n, h in identities.items()) or any(sha(base/n) != h for n, h in fingerprint.items()):
        raise ValueError('accepted producer changed')
    if any(p.read_bytes() != data for p, data in inputs.items()):
        raise ValueError('source changed during test')
    for path, data in inputs.items():
        snap = dist/'source-snapshot'/path.name;snap.parent.mkdir(exist_ok=True);snap.write_bytes(data)
    result = dict(passed=all(r['passed'] for r in runs), control=args.control, runs=runs,
                  acceptanceSha256=sha(args.acceptance), baseIdentity=identities, executableSha256=sha(exe),
                  commands=commands, linkCommand=link, driverSha256=sha(Path(__file__)),
                  sourceBindings={str(p): sha(p) for p in inputs}, gateOriginalSha256=sha(own/'exit_gate.c'),
                  scope='Live CPU executes Thumb, then a foreign admitted request is held across closure. '
                        'No early detach; 10000 late calls rejected; replacement gate isolated. '
                        'No CPU deallocation, factory, DMA/native-kick drain, module unload or public API completion.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    return 0 if result['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
