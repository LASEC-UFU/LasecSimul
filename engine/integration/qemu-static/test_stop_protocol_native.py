"""Exercise controlled owner callbacks, I/O timeout/retry and native TLS join.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = '70d758e023c491fcd9826faeda594e2d5d307905'
INPUTS = ('core/src/mcu/qemu/QemuProcessManager.cpp',
    'core/test/core/mcu/QemuProcessManagerTest.cpp', 'core/test/core/mcu/InprocLifecycleFake.cpp',
    'core/CMakeLists.txt', 'engine/integration/inproc/thread-test-reference/CMakeLists.txt')
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()


def run_cases(current, reference):
    runs = []
    for label, path in [('current', current), ('before-protocol-component', reference)]:
        path = path.resolve()
        run = subprocess.run([str(path)], cwd=path.parent, capture_output=True, text=True, timeout=15)
        runs.append({'producer': label, 'executable': str(path), 'executableSha256': sha(path),
                     'returncode': run.returncode, 'stdout': run.stdout, 'stderr': run.stderr})
    if (runs[0]['returncode'] != 0 or 'I/O request pending=1 owner-serviced=1 timeout=1 retry=1 native-joined=1' not in runs[0]['stdout'] or
        runs[1]['returncode'] != 1 or
        'in-process stop must service owner work while I/O cleanup waits; requested=1 serviced=0' not in runs[1]['stderr']):
        raise ValueError('native owner/I/O shutdown regression differs: '+json.dumps(runs))
    return runs


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('test', 'reference-test', 'reference-source', 'fake-dll', 'core', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    before = subprocess.run(['git', 'show', REFERENCE+':'+INPUTS[0]], cwd=ROOT,
                            capture_output=True, check=True).stdout
    if hashlib.sha256(before).hexdigest() != sha(args.reference_source):
        raise ValueError('native stop protocol reference source changed')
    cache = (args.reference_test.resolve().parents[1]/'CMakeCache.txt').read_text()
    configured = next(line.split('=', 1)[1] for line in cache.splitlines() if line.startswith('LQEMU_LEGACY_SOURCE:'))
    if Path(configured).resolve() != args.reference_source.resolve():
        raise ValueError('native stop reference build selects another component')
    runs = run_cases(args.test, args.reference_test)
    args.output.write_text(json.dumps({'passed': True, 'referenceCommit': REFERENCE,
        'referenceSourceSha256': sha(args.reference_source), 'coreSha256': sha(args.core),
        'fakeDll': str(args.fake_dll.resolve()), 'fakeDllSha256': sha(args.fake_dll),
        'inputs': {name: sha(ROOT/name) for name in INPUTS}, 'fixtureSha256': sha(Path(__file__)),
        'runs': runs, 'timeoutWhileIoHeld': True, 'ownerWorkServicedDuringIo': True,
        'retryAfterIoReleaseAndNativeTlsJoin': True}, indent=2)+'\n')
    print('native CPU/I/O shutdown: passed; old component rejected')
