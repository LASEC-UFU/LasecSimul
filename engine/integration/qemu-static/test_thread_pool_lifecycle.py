#!/usr/bin/env python3
"""Build/run owned-pool resource contracts against real QEMU AIO objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import shlex
import subprocess
import time
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    source = Path(__file__).with_name('thread-pool-lifecycle-test.c')
    entries = json.loads((build / 'compile_commands.json').read_text())
    entry = next(e for e in entries if e['file'].replace('\\', '/').endswith('/util/thread-pool.c'))
    command = entry.get('arguments') or shlex.split(entry['command'])
    object_path = build / 'lqemu-pool-lifecycle.obj'
    command[command.index('-o') + 1] = str(object_path)
    command[command.index('-c') + 1] = str(source)
    subprocess.run(command, cwd=entry['directory'], check=True)
    response = (build / 'tests/unit/test-thread-pool.exe.rsp').read_text()
    response = response.replace('tests/unit/test-thread-pool.exe.p/test-thread-pool.c.obj', 'lqemu-pool-lifecycle.obj')
    response_path = build / 'lqemu-pool-lifecycle.rsp'
    response_path.write_text(response)
    fixture = build / 'lqemu-pool-lifecycle-stderr.c'
    fixture.write_text('#include <stdio.h>\nFILE *lqemu_stderr(void) { return stderr; }\n')
    executable = build / 'lqemu-pool-lifecycle.exe'
    subprocess.run(['cc', '-m64', '@' + str(response_path), str(fixture), '-liconv', '-o', str(executable)], cwd=build, check=True)
    started = time.monotonic()
    run = subprocess.run([str(executable)], cwd=build, capture_output=True, text=True, timeout=45)
    text = run.stdout + run.stderr
    checks = ('ok limits:', 'ok retirement:', 'ok callbacks:', 'ok teardown:')
    result = {'scope': 'owned pool only; real AIO, worker limits, idle retirement, nested callbacks and Windows handle count',
              'passed': run.returncode == 0 and all(marker in text for marker in checks), 'returncode': run.returncode,
              'seconds': time.monotonic() - started, 'output': text, 'executable_sha256': sha(executable),
              'sources': {p.relative_to(ROOT).as_posix(): sha(p) for p in (source, source.with_name('thread-pool.c'))}}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print(text)
    raise SystemExit(0 if result['passed'] else 1)
