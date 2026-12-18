#!/usr/bin/env python3
"""Run QEMU's real pool contracts with the development build's static objects.
The library profile needs its stderr provider and explicit libiconv when linking
unit programs; these additions do not replace pool/AIO/coroutine behavior.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import re
from pathlib import Path
import subprocess
import time

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    fixture = build / 'lqemu-pool-unit-stderr.c'
    fixture.write_text('#include <stdio.h>\nFILE *lqemu_stderr(void) { return stderr; }\n')
    executable = build / 'lqemu-pool-unit.exe'
    subprocess.run(['cc', '-m64', '@tests/unit/test-thread-pool.exe.rsp', str(fixture), '-liconv', '-o', str(executable)], cwd=build, check=True)
    started = time.monotonic()
    run = subprocess.run([str(executable)], cwd=build, capture_output=True, text=True, timeout=90)
    output = run.stdout + run.stderr
    cases = ('submit', 'submit-aio', 'submit-co', 'submit-many', 'cancel', 'cancel-async')
    passed = run.returncode == 0 and all(re.search(r'^ok \d+ /thread-pool/' + re.escape(name) + r'$', output, re.M) for name in cases)
    result = {'scope': 'six real QEMU thread-pool contracts; static unit executable, not MCU integration',
              'passed': passed, 'returncode': run.returncode, 'seconds': time.monotonic() - started,
              'executable_sha256': hashlib.sha256(executable.read_bytes()).hexdigest(),
              'pool_object_sha256': hashlib.sha256((build / 'libqemuutil.a.p/util_thread-pool.c.obj').read_bytes()).hexdigest(),
              'output': output}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print(output)
    raise SystemExit(0 if passed else 1)
