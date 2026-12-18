#!/usr/bin/env python3
"""Run real QEMU AIO contracts in the static development-library profile.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import time
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--test', choices=('test-aio', 'test-aio-multithread'), required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    entries = json.loads((build / 'compile_commands.json').read_text())
    source_entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/util/aio-win32.c'))
    header = (Path(source_entry['directory']) / source_entry['file']).resolve().parents[1] / 'include/block/aio.h'
    unit_object = build / f'tests/unit/{args.test}.exe.p/{args.test}.c.obj'
    if header.stat().st_mtime_ns > unit_object.stat().st_mtime_ns:
        raise ValueError('AIO unit object predates the installed context header; rebuild the unit target')
    fixture = build / 'lqemu-aio-unit-stderr.c'
    fixture.write_text('#include <stdio.h>\nFILE *lqemu_stderr(void) { return stderr; }\n')
    executable = build / f'lqemu-{args.test}.exe'
    subprocess.run(['cc', '-m64', f'@tests/unit/{args.test}.exe.rsp', str(fixture), '-liconv', '-o', str(executable)], cwd=build, check=True)
    started = time.monotonic()
    run = subprocess.run([str(executable)], cwd=build, capture_output=True, text=True, timeout=120)
    output = run.stdout + run.stderr
    cases = re.findall(r'^ok (\d+) (.+)$', output, re.M)
    plan = re.search(r'^1\.\.(\d+)$', output, re.M)
    passed = run.returncode == 0 and bool(plan) and len(cases) == int(plan[1]) and {int(c[0]) for c in cases} == set(range(1, int(plan[1]) + 1))
    result = {'scope': 'real QEMU AIO unit contracts; not a distribution approval', 'test': args.test,
              'passed': passed, 'returncode': run.returncode, 'cases': cases, 'seconds': time.monotonic() - started,
              'executable_sha256': hashlib.sha256(executable.read_bytes()).hexdigest(),
              'aio_object_sha256': hashlib.sha256((build / 'libqemuutil.a.p/util_aio-win32.c.obj').read_bytes()).hexdigest(), 'output': output}
    result['context_header_sha256'] = hashlib.sha256(header.read_bytes()).hexdigest()
    result['unit_object_sha256'] = hashlib.sha256(unit_object.read_bytes()).hexdigest()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print(output)
    raise SystemExit(0 if passed else 1)
