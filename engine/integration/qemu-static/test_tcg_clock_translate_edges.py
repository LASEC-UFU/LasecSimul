#!/usr/bin/env python3
"""Reuse verified component clock objects for host rounding/future edge tests.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import shutil
from pathlib import Path
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def test(build, component_report):
    component = json.loads(component_report.read_text())
    assert component['passed'] and component['probe'] == 'clock-restore'
    own = Path(__file__).resolve().parents[2] / 'cpu/tcg'
    for name, key in [('clock_translate.c', 'clockTranslateSourceSha256'), ('clock_restore.h', 'clockRestoreHeaderSha256'),
                      ('clock_wire.c', 'clockWireSourceSha256'), ('clock_wire.h', 'clockWireHeaderSha256')]:
        assert sha(own / name) == component[key]
    objects = []
    for suffix in ('-clock-wire.obj', '-clock-translate.obj'):
        names = [n for n in component['fixtureObjects'] if n.endswith(suffix)]
        assert len(names) == 1
        obj = build / names[0]
        assert sha(obj) == component['fixtureObjects'][obj.name]
        objects.append(obj)
    fixture = Path(__file__).with_name('clock-translate-edges-test.c')
    obj = build / 'lqemu-clock-translate-edges.obj'
    exe = obj.with_suffix('.exe')
    command = list(component['compileCommands'][0])
    for flag, value in [('-c', str(fixture.resolve())), ('-o', str(obj)), ('-MF', str(obj)+'.d'), ('-MQ', str(obj))]:
        if flag in command:
            command[command.index(flag)+1] = value
    assert sha(Path(shutil.which(command[0]))) == component['compilerSha256']
    identity = {n: sha(build / n) for n in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    subprocess.run(command, cwd=build, check=True)
    link = [command[0], '-o', str(exe), str(obj), *map(str, objects), '-lm']
    subprocess.run(link, cwd=build, check=True)
    run = subprocess.run([str(exe)], cwd=build, capture_output=True, text=True, timeout=10)
    assert identity == {n: sha(build / n) for n in identity}
    return dict(passed=run.returncode == 0 and 'rounding_modes=4 future_modes=2 carry_limit=1 deadline_cases=9' in run.stdout,
                returncode=run.returncode, output=run.stdout+run.stderr, compileCommand=command, linkCommand=link,
                driverSha256=sha(Path(__file__)), fixtureSha256=sha(fixture), compilerSha256=component['compilerSha256'],
                componentReportSha256=sha(component_report), objectSha256=sha(obj), executableSha256=sha(exe),
                componentObjects={o.name: sha(o) for o in objects}, unchangedRuntime=identity,
                scope='Pure clock translation and ceil Core-ps deadline planning under four host rounding modes; '
                      'future origins, fractional shifts, subnormal sticky bits, rational phase borrow and finite time limits; '
                      'not native CPU/device load, event enqueue or production')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--component-report', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    result = test(args.build.resolve(), args.component_report)
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    raise SystemExit(0 if result['passed'] else 1)
