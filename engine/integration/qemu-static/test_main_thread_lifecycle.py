"""Replay the controlled native-thread shutdown regression and bind real reloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
REFERENCE_COMMIT = '987a28878e7860a1e86ea9044a8f216e5c258ee5'
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('test', 'legacy-test', 'legacy-source', 'fake-dll', 'core',
                 'lifecycle', 'acceptance', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    source_name = 'core/src/mcu/qemu/QemuProcessManager.cpp'
    old = subprocess.run(['git', 'show', REFERENCE_COMMIT+':'+source_name],
                         cwd=ROOT, capture_output=True, check=True).stdout
    if hashlib.sha256(old).hexdigest() != sha(args.legacy_source):
        raise ValueError('legacy component source differs from frozen reference')
    acceptance = json.loads(args.acceptance.read_text())
    lifecycle = json.loads(args.lifecycle.read_text())
    if (not acceptance['passed'] or not lifecycle['passed'] or not lifecycle['expectMainJoin'] or
        lifecycle['coreSha256'] != sha(args.core) or acceptance['coreSha256'] != sha(args.core) or
        any(lifecycle['binary'][key] != acceptance[key] for key in ('dllSha256', 'exeSha256')) or
        lifecycle['fixtureSha256'] != sha(ROOT/'engine/benchmarks/lib/stm32-fiber-exit.mjs')):
        raise ValueError('native thread lifecycle/runtime evidence selects another producer or fixture')
    joined = sum('main thread joined' in line for line in lifecycle['lifecycle'])
    returned = sum('lqemu_main voltou' in line for line in lifecycle['lifecycle'])
    if joined != lifecycle['rounds']+2 or returned != joined:
        raise ValueError('native thread reload coverage incomplete')
    runs = []
    for label, path in (('current', args.test), ('legacy-component', args.legacy_test)):
        path = path.resolve()
        run = subprocess.run([str(path)], cwd=path.parent, capture_output=True, text=True, timeout=15)
        runs.append({'producer': label, 'executable': str(path), 'executableSha256': sha(path), 'returncode': run.returncode,
                     'stdout': run.stdout, 'stderr': run.stderr})
    passed = (runs[0]['returncode'] == 0 and 'QemuProcessManager fake process lifecycle passed' in runs[0]['stdout'] and
              runs[1]['returncode'] == 1 and
              'in-process stop must time out until native thread cleanup finishes' in runs[1]['stderr'])
    inputs = {name: sha(ROOT/name) for name in (source_name,
        'core/test/core/mcu/QemuProcessManagerTest.cpp', 'core/test/core/mcu/InprocLifecycleFake.cpp',
        'core/CMakeLists.txt', 'engine/integration/inproc/thread-test-reference/CMakeLists.txt')}
    args.output.write_text(json.dumps({'passed': passed,
        'scope': 'controlled entry/TLS teardown regression plus real DLL reloads; no module unload or complete QEMU resource cleanup approval',
        'coreSha256': sha(args.core), 'fakeDllSha256': sha(args.fake_dll),
        'legacySourceCommit': REFERENCE_COMMIT, 'legacySourceSha256': sha(args.legacy_source),
        'inputs': inputs, 'fixtureSha256': sha(Path(__file__)), 'runs': runs,
        'nativeMainThreadsJoined': joined, 'lifecycleSha256': sha(args.lifecycle),
        'runtimeAcceptanceSha256': sha(args.acceptance)}, indent=2)+'\n')
    print('native main thread lifecycle:', 'passed' if passed else 'FAILED')
    raise SystemExit(0 if passed else 1)
