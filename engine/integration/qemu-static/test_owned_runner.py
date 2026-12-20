"""Run the same experimental DLL with the owned runner disabled and enabled.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'production-core', 'native-build', 'build-report',
                 'acceptance', 'output-prefix'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    build = json.loads(args.build_report.read_text())
    accepted = json.loads(args.acceptance.read_text())
    dist = Path(build['dist'])
    identity = {name: sha(dist / name) for name in ('qemu-system-arm.exe', 'lqemu-arm.dll')}
    production = {'coreSha256': sha(args.production_core),
                  'exeSha256': sha(args.native_build / 'qemu-system-arm.exe'),
                  'dllSha256': sha(args.native_build / 'lqemu-arm.dll')}
    if (not build['passed'] or not accepted['passed'] or
            sha(args.acceptance) != build['baseAcceptanceSha256'] or
            any(production[key] != accepted[key] for key in production) or
            identity['qemu-system-arm.exe'] != build['exeSha256'] or
            identity['lqemu-arm.dll'] != build['dllSha256']):
        raise ValueError('build/acceptance binary identity mismatch')
    for name, digest in build['ownSources'].items():
        if sha(ROOT / name) != digest:
            raise ValueError('built own source changed: ' + name)
    core_sha = sha(args.core)
    if core_sha == production['coreSha256']:
        raise ValueError('experimental Core must be distinct')
    runs = []
    for enabled in (0, 1):
        env = dict(os.environ, LASECSIMUL_QEMU_INPROC='fiber',
                   LASECSIMUL_LQEMU_TRACE='1', LASECSIMUL_LQEMU_CLOCK='rational',
                   LASECSIMUL_LQEMU_OWNED_RUNNER=str(enabled))
        for name in ('RCU_STOP', 'RCU_SELFTEST', 'TCG_RELEASE', 'CPU_TCG_RELEASE',
                     'CPU_TCG_SELFTEST', 'TCG_CONTEXT_RELEASE', 'TCG_CONTEXT_SELFTEST',
                     'CPU_WORK_SELFTEST', 'IO_CLEANUP', 'DRAIN_THROUGH_IO',
                     'DRAIN_THROUGH_IO_SELFTEST'):
            env['LASECSIMUL_LQEMU_' + name] = '1'
        for name in ('MEMORY', 'STORAGE', 'TLB', 'BITBAND'):
            env['LASECSIMUL_LQEMU_' + name] = 'owned'
        output = Path(str(args.output_prefix) + '-' + str(enabled) + '.json')
        log = output.with_suffix('.log')
        if output.exists() or log.exists():
            raise ValueError('refusing to overwrite observation: ' + str(output))
        command = ['node', 'engine/benchmarks/lib/stm32-fiber-exit.mjs',
                   '--core', str(args.core.resolve()), '--qemu-arm',
                   str(dist / 'qemu-system-arm.exe'), '--rodadas', '6',
                   '--expect-main-thread-join', '1', '--expect-context-release', '1',
                   '--expect-cpu-work-drain', '1', '--expect-io-cleanup', '1',
                   '--expect-owner-cleanup', '1', '--log', str(log), '--saida', str(output)]
        command += ['--expect-firmware-selftests', '1']
        if build.get('exitGateProbe') and enabled:
            command += ['--expect-exit-gate-probe', '1']
        run = subprocess.run(command, cwd=ROOT, env=env, capture_output=True,
                             text=True, timeout=180)
        report = json.loads(output.read_text())
        raw = log.read_text(encoding='utf-8')
        attached = re.findall(r'\[LQEMU_OWNED\] attached owner=(\d+) clock=rational SysTick=Core', raw)
        detached = [dict(re.findall(r'(\w+)=(\d+)', line)) for line in
                    report['ownedLifecycle'] if '[LQEMU_OWNED] detached ' in line]
        owners = set(re.findall(r'\[LQEMU_HOST\] fibra (?:criada|finalizada)[^\n]*thread=(\d+)', raw))
        order = re.findall(r'\[LQEMU_OWNED\] (attached|detached)|\[LQEMU_HOST\] (fibra finalizada)', raw)
        events = [a or b for a, b in order]
        expected = ['fibra finalizada'] + ['attached', 'detached', 'fibra finalizada'] * 7
        owned_ok = (len(owners) == 1 and attached == [next(iter(owners))] * 7 and
                    len(detached) == 7 and events == expected and
                    all(set(row) == {'owner', 'slices', 'instructions', 'events', 'idle',
                                     'native', 'rates', 'forwarded', 'bindings'} and
                        row['owner'] in owners and row['bindings'] == '0' and
                        all(int(row[k]) > 0 for k in ('slices', 'instructions', 'events',
                                                      'idle', 'native', 'rates', 'forwarded'))
                        for row in detached)) if enabled else not report['ownedLifecycle']
        passed = (run.returncode == 0 and report['passed'] and report['rounds'] == 6 and
                  report['coreSha256'] == core_sha and
                  report['binary']['exeSha256'] == identity['qemu-system-arm.exe'] and
                  report['binary']['dllSha256'] == identity['lqemu-arm.dll'] and owned_ok and
                  '[LQEMU_OWNED] refused' not in raw)
        runs.append(dict(enabled=enabled, passed=passed, report=str(output),
                         reportSha256=sha(output), logSha256=sha(log), command=command,
                         environment={k: v for k, v in env.items() if k.startswith('LASECSIMUL_')},
                         returncode=run.returncode, stdout=run.stdout, stderr=run.stderr,
                         ownerThreads=sorted(owners), detached=detached, ownedChecks=owned_ok))
        print(f'owned runner {enabled}: {"passed" if passed else "FAILED"}', flush=True)
        if not passed:
            break
    if (sha(args.core) != core_sha or sha(args.production_core) != production['coreSha256'] or
            any(sha(args.native_build / name) != build['baseIdentity'][name] for name in identity) or
            any(sha(dist / name) != digest for name, digest in identity.items())):
        raise ValueError('binary changed during campaign')
    passed = len(runs) == 2 and all(run['passed'] for run in runs)
    result = dict(passed=passed, runs=runs, production=production, coreSha256=core_sha,
                  buildReportSha256=sha(args.build_report), acceptanceSha256=sha(args.acceptance),
                  driverSha256=sha(Path(__file__)),
                  fixtureSha256=sha(ROOT / 'engine/benchmarks/lib/stm32-fiber-exit.mjs'),
                  scope='Opt-in real Core fiber with ARM runner, Core SysTick queue, WFI and synchronous '
                        'foreign SysTick operations. Same-DLL disabled control; no public CPU table, '
                        'whole-system timing equivalence, complete teardown, production promotion or speed acceptance.')
    Path(str(args.output_prefix) + '-campaign.json').write_text(json.dumps(result, indent=2) + '\n')
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
