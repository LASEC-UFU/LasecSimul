"""Same-DLL controls for owned-runner pacing and virtual pin intervals.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
from test_owned_runner import ROOT, sha


def analyze_signals(runs):
    signal_runs = []
    for run in runs:
        path = Path(run['report'])
        if sha(path) != run['sha256']:
            raise ValueError('observation changed: ' + str(path))
        if run['case'] == 'signals':
            signal_runs.append(json.loads(path.read_text()))
    fields = [('systick', 'medianNs'), ('uart', 'medianBitNs'),
              ('pwm', 'periodNs'), ('pwm', 'highNs'), ('pwm', 'deadTimeNs')]
    differences = []
    if len(signal_runs) == 2:
        for i in range(5):
            for domain, field in fields:
                before = signal_runs[0]['runs'][i]['measured'][domain][field]
                after = signal_runs[1]['runs'][i]['measured'][domain][field]
                if before != after:
                    differences.append(dict(factor=signal_runs[0]['runs'][i]['factor'],
                                            domain=domain, field=field, disabled=before, enabled=after))
    equal = len(signal_runs) == 2 and not differences
    stable = len(signal_runs) == 2 and all(
        report['runs'][i]['measured'][domain][field] == report['runs'][0]['measured'][domain][field]
        for report in signal_runs for i in range(1, 5) for domain, field in fields)
    return dict(signalIntervalsEqual=equal, factorIntervalsStable=stable, signalDifferences=differences)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build-report', 'lifecycle-campaign', 'production-core', 'output-prefix'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    build = json.loads(args.build_report.read_text())
    lifecycle = json.loads(args.lifecycle_campaign.read_text())
    if (not build['passed'] or not lifecycle['passed'] or
            sha(args.build_report) != lifecycle['buildReportSha256']):
        raise ValueError('accepted owned-runner lifecycle/build mismatch')
    for name, digest in build['ownSources'].items():
        if sha(ROOT / name) != digest:
            raise ValueError('built source changed: ' + name)
    base, dist = Path(build['build']), Path(build['dist'])
    core = Path(lifecycle['runs'][1]['command'][3])
    if (sha(core) != lifecycle['coreSha256'] or
            sha(args.production_core) != lifecycle['production']['coreSha256'] or
            any(sha(base / n) != h for n, h in build['baseIdentity'].items()) or
            sha(dist / 'lqemu-arm.dll') != build['dllSha256'] or
            sha(dist / 'qemu-system-arm.exe') != build['exeSha256']):
        raise ValueError('binary identity mismatch')
    runs = []
    for enabled in (0, 1):
        env = dict(os.environ, **lifecycle['runs'][enabled]['environment'],
                   LASECSIMUL_ESP32_TIMING='exact')
        for case in ('signals', 'idle', 'irq100k'):
            output = Path(str(args.output_prefix) + f'-{enabled}-{case}.json')
            if output.exists():
                raise ValueError('refusing to overwrite observation: ' + str(output))
            fixture = 'stm32-speed-signals.mjs' if case == 'signals' else 'stm32-system-speed.mjs'
            command = ['node', 'engine/benchmarks/lib/' + fixture, '--core', str(core),
                       '--qemu-arm', str(dist / 'qemu-system-arm.exe'), '--saida', str(output)]
            if case != 'signals':
                image = 'ocioso.elf' if case == 'idle' else 'irq-100k.elf'
                command += ['--stm32-image', 'engine/benchmarks/firmware/stm32/build/' + image,
                            '--duration-ms', '3000', '--warmup-ms', '1000']
            run = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True, timeout=180)
            report = json.loads(output.read_text())
            log = report.get('coreLog', '')
            attached = re.findall(r'\[LQEMU_OWNED\] attached owner=(\d+)', log)
            detached = [dict(re.findall(r'(\w+)=(\d+)', line)) for line in log.splitlines()
                        if '[LQEMU_OWNED] detached ' in line]
            owner = re.findall(r'\[LQEMU_HOST\] fibra criada[^\n]*thread=(\d+)', log)
            owned_ok = (len(attached) == len(detached) == len(owner) == 1 and attached == owner and
                        detached[0]['owner'] == owner[0] and detached[0]['bindings'] == '0' and
                        all(int(detached[0][k]) > 0 for k in ('slices', 'instructions', 'events', 'idle', 'native'))
                        ) if enabled else not attached and not detached
            h = report.get('hashes', {})
            ok = (run.returncode == 0 and report['passed'] and owned_ok and
                  report['requestedFactors'] == [1, 1.5, 2, 2.5, 3] and len(report['runs']) == 5 and
                  h.get('core') == lifecycle['coreSha256'] and
                  h.get('qemu') == build['exeSha256'] and h.get('dll') == build['dllSha256'])
            runs.append(dict(enabled=enabled, case=case, passed=ok, report=str(output), sha256=sha(output),
                             command=command, returncode=run.returncode, stdout=run.stdout, stderr=run.stderr,
                             detached=detached,
                             achievedFiveFactors=report.get('measuredFiveFactorsWithinTolerance'),
                             rates=[dict(factor=r['factor'], circuit=r['circuitRate'], mcu=r['mcuRate'])
                                    for r in report['runs']] if case != 'signals' else None))
            print(f'owned={enabled} {case}: {"passed" if ok else "FAILED"}', flush=True)
            if not ok:
                break
        if not runs[-1]['passed']:
            break
    # Compare measurements, not merely each fixture's success boolean.
    signal_analysis = analyze_signals(runs)
    if (sha(core) != lifecycle['coreSha256'] or
            sha(args.production_core) != lifecycle['production']['coreSha256'] or
            any(sha(base / n) != h for n, h in build['baseIdentity'].items()) or
            sha(dist / 'lqemu-arm.dll') != build['dllSha256']):
        raise ValueError('binary changed during campaign')
    passed = (len(runs) == 6 and all(r['passed'] for r in runs) and
              signal_analysis['signalIntervalsEqual'] and signal_analysis['factorIntervalsStable'])
    result = dict(passed=passed, functionalCasesPassed=len(runs) == 6 and all(r['passed'] for r in runs),
                  **signal_analysis, runs=runs,
                  buildReportSha256=sha(args.build_report), lifecycleCampaignSha256=sha(args.lifecycle_campaign),
                  driverSha256=sha(Path(__file__)),
                  scope='Same-DLL disabled/enabled controls: five dynamic pacing factors on one MCU, '
                        'SysTick/UART/PWM virtual pin intervals, idle and IRQ100k achieved rates. '
                        'Performance shortfall remains explicit, independently of functional pass. '
                        'No full event-trace equivalence, audio/DMA/multiple-board or production acceptance.')
    Path(str(args.output_prefix) + '-campaign.json').write_text(json.dumps(result, indent=2) + '\n')
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())
