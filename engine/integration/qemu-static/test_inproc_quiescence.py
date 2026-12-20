"""Controlled pre-quiescence timeout/retry plus real held-request DLL evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = '148063d0e21bbd1e72476be2cc0ef4489caae5d1'
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('test', 'reference-test', 'reference-source', 'native-campaign', 'held-campaign',
                 'fake-dll', 'core', 'production-core', 'acceptance', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    original = subprocess.run(['git', 'show', REFERENCE+':core/src/mcu/qemu/QemuProcessManager.cpp'],
                              cwd=ROOT, capture_output=True, check=True).stdout
    if hashlib.sha256(original).hexdigest() != sha(args.reference_source):
        raise ValueError('reference source differs from pre-quiescence commit')
    accepted = json.loads(args.acceptance.read_text())
    if not accepted['passed'] or sha(args.production_core) != accepted['coreSha256']:
        raise ValueError('production Core changed')
    runs = []
    for label, path in [('current', args.test), ('before', args.reference_test)]:
        run = subprocess.run([str(path.resolve())], cwd=path.parent, capture_output=True, text=True, timeout=20)
        runs.append(dict(label=label, sha256=sha(path), returncode=run.returncode,
                         stdout=run.stdout, stderr=run.stderr))
    controlled = (runs[0]['returncode'] == 0 and
                  'owner quiescence timeout=1 retry=1 no-early-io=1 native-joined=1' in runs[0]['stdout'] and
                  'wake admission timeout=1 retry=1 rejected=1 late=30000 replacement-isolated=1' in runs[0]['stdout'] and
                  runs[1]['returncode'] == 1 and
                  'owner must become quiescent before I/O shutdown' in runs[1]['stderr'])
    campaigns = []
    for label, path in [('unwrapped', args.native_campaign), ('held-request-test-only', args.held_campaign)]:
        campaign = json.loads(path.read_text())
        ok = campaign['passed'] and campaign['coreSha256'] == sha(args.core)
        observations = []
        for row in campaign['runs']:
            report_path = Path(row['report'])
            if sha(report_path) != row['reportSha256']:
                raise ValueError('native observation changed')
            report = json.loads(report_path.read_text())
            parked = sum('owner quiescent' in text for text in report['lifecycle'])
            held = report['exitGateLifecycle']
            expected_held = 21 if label == 'held-request-test-only' and row['enabled'] else 0
            ok = ok and report['passed'] and parked == 8 and len(held) == expected_held
            observations.append(dict(enabled=row['enabled'], checks=len(report['checks']),
                                     ownerQuiescent=parked, heldMarkers=len(held), reportSha256=sha(report_path)))
        campaigns.append(dict(label=label, passed=bool(ok), sha256=sha(path), observations=observations))
    inputs = [ROOT/name for name in ['core/src/mcu/qemu/QemuProcessManager.cpp',
              'core/src/mcu/qemu/InprocWakeTarget.hpp', 'core/test/core/mcu/QemuProcessManagerTest.cpp',
              'core/test/core/mcu/InprocLifecycleFake.cpp', 'core/CMakeLists.txt',
              'engine/integration/inproc/wake-test-reference/CMakeLists.txt']]
    result = dict(passed=controlled and all(c['passed'] for c in campaigns), controlled=runs,
                  referenceCommit=REFERENCE, referenceSourceSha256=sha(args.reference_source),
                  nativeCampaigns=campaigns, coreSha256=sha(args.core), productionCoreSha256=sha(args.production_core),
                  fakeDllSha256=sha(args.fake_dll), driverSha256=sha(Path(__file__)),
                  inputs={str(p.relative_to(ROOT)): sha(p) for p in inputs},
                  scope='Protocol 3 explicitly waits for owner quiescence before I/O shutdown. '
                        'Controlled timeout/retry and same old-Core negative; full Core runs normal DLL and '
                        'separate test-only held-request DLL. No CPU factory/deallocation, DMA/all-producer '
                        'drain, module unload, whole public backend, speed acceptance or production promotion.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('Core owner quiescence:', result['passed'])
    return 0 if result['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
