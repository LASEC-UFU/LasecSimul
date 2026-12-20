"""Controlled host wake admission regression, current versus pre-fix Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = 'ba735e430fb2f002f0089cf3288b1f48c9a598ea'
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('test', 'legacy-test', 'reference-source', 'fake-dll', 'core',
                 'native-build', 'inventory', 'acceptance', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    reference = subprocess.run(['git','show',REFERENCE+':core/src/mcu/qemu/QemuProcessManager.cpp'],
                               cwd=ROOT,capture_output=True,check=True).stdout
    if hashlib.sha256(reference).hexdigest()!=sha(args.reference_source):
        raise ValueError('pre-fix source differs from the reference commit')
    base = json.loads(args.acceptance.read_text())
    identity = dict(exeSha256=sha(args.native_build/'qemu-system-arm.exe'),
                    dllSha256=sha(args.native_build/'lqemu-arm.dll'),coreSha256=sha(args.core))
    if not base['passed'] or base['inventorySha256']!=sha(args.inventory) or any(
            base[key]!=value for key,value in identity.items()):
        raise ValueError('production baseline differs from accepted profile')
    runs = []
    for label, path in [('current',args.test),('pre-fix-component',args.legacy_test)]:
        run = subprocess.run([str(path.resolve())],cwd=path.parent,capture_output=True,text=True,timeout=20)
        runs.append(dict(producer=label,executable=str(path.resolve()),executableSha256=sha(path),
                         returncode=run.returncode,stdout=run.stdout,stderr=run.stderr))
    passed = (runs[0]['returncode']==0 and
              'wake admission timeout=1 retry=1 rejected=1 late=30000 replacement-isolated=1' in runs[0]['stdout'] and
              'QemuProcessManager fake process lifecycle passed' in runs[0]['stdout'] and
              runs[1]['returncode']==1 and
              'in-process stop must drain admitted wake callbacks within its deadline' in runs[1]['stderr'])
    paths = ['core/src/mcu/qemu/QemuProcessManager.cpp','core/src/mcu/qemu/InprocWakeTarget.hpp',
             'core/test/core/mcu/QemuProcessManagerTest.cpp','core/test/core/mcu/QemuProcessManagerInstrumented.cpp',
             'core/test/core/mcu/InprocLifecycleFake.cpp','core/CMakeLists.txt',
             'engine/integration/inproc/wake-test-reference/CMakeLists.txt']
    if any(sha(path)!=identity[key] for key,path in [('exeSha256',args.native_build/'qemu-system-arm.exe'),
           ('dllSha256',args.native_build/'lqemu-arm.dll'),('coreSha256',args.core)]):
        raise ValueError('production binaries changed during test')
    report = dict(passed=passed,referenceCommit=REFERENCE,referenceSourceSha256=sha(args.reference_source),
                  fixtureSha256=sha(Path(__file__)),fakeDllSha256=sha(args.fake_dll),
                  acceptanceSha256=sha(args.acceptance),inventorySha256=sha(args.inventory),
                  production=identity,inputs={p:sha(ROOT/p) for p in paths},runs=runs,
                  scope='Host Core source with controlled DLL callback and SetEvent delay; drain timeout/retry, '
                        'late callback and replacement-session isolation. Closed destinations stay pinned with legacy modules; '
                        'not general CPU/DMA admission, module unload, full new backend or production-binary promotion.')
    args.output.write_text(json.dumps(report,indent=2)+'\n')
    print('wake admission lifecycle:', 'passed' if passed else 'FAILED')
    raise SystemExit(0 if passed else 1)
