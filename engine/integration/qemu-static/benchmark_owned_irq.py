"""Interleaved same-DLL IRQ100k controls, including the retained processing.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess

ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build-report', 'lifecycle-campaign', 'output-prefix'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--duration-ms', type=int, default=4000)
    parser.add_argument('--comparison', choices=['pipeline', 'rearm'], default='pipeline')
    parser.add_argument('--owner-cpu', type=int)
    parser.add_argument('--host-telemetry', action='store_true')
    parser.add_argument('--host-frequency', action='store_true')
    args = parser.parse_args()
    build = json.loads(args.build_report.read_text())
    life = json.loads(args.lifecycle_campaign.read_text())
    if (not build['passed'] or build.get('pcSampling') or build.get('exitGateProbe') or
            not life['passed'] or life['buildReportSha256'] != sha(args.build_report)):
        raise ValueError('a normal DLL with a matching functional lifecycle campaign is required')
    dist = Path(build['dist'])
    core = Path(life['runs'][1]['command'][3])
    if sha(core) != life['coreSha256'] or sha(dist / 'lqemu-arm.dll') != build['dllSha256']:
        raise ValueError('measured binaries differ')
    for name, digest in build['ownSources'].items():
        if sha(ROOT / name) != digest:
            raise ValueError('built source changed: ' + name)
    rows = []
    index = Path(str(args.output_prefix) + '-index.json')
    if index.exists():
        raise ValueError('refusing to overwrite campaign')
    # Alternating order, then reversed, then alternating again. No concurrent
    # compilations/other benchmarks should be started during this campaign.
    for i, case in enumerate(('owned', 'native', 'retained', 'retained', 'native',
                              'owned', 'owned', 'native', 'retained')):
        path = Path(str(args.output_prefix) + f'-{i}-{case}.json')
        if path.exists():
            raise ValueError('refusing to overwrite observation: ' + str(path))
        env = dict(os.environ, **life['runs'][1]['environment'])
        old_pipeline = case == 'retained' and args.comparison == 'pipeline'
        env.update(LASECSIMUL_ESP32_TIMING='exact', LASECSIMUL_LQEMU_OWNED_PROFILE='0',
                   LASECSIMUL_LQEMU_TIMER_TRACE='0',
                   LASECSIMUL_LQEMU_OWNED_RUNNER='0' if case == 'native' else '1',
                   LASECSIMUL_LQEMU_RETAINED_FINISH='1' if old_pipeline else '0',
                   LASECSIMUL_LQEMU_RETAINED_IDLE='1' if old_pipeline else '0',
                   LASECSIMUL_LQEMU_RETAINED_REARM_EXIT='1' if case == 'retained' else '0')
        command = ['node', 'engine/benchmarks/lib/stm32-system-speed.mjs', '--core', str(core),
                   '--qemu-arm', str(dist / 'qemu-system-arm.exe'), '--stm32-image',
                   'engine/benchmarks/firmware/stm32/build/irq-100k.elf', '--factors', '0',
                   '--duration-ms', str(args.duration_ms), '--warmup-ms', '1000', '--saida', str(path)]
        if args.owner_cpu is not None:command += ['--owner-cpu', str(args.owner_cpu)]
        if args.host_telemetry or args.host_frequency:command += ['--host-telemetry', '1']
        if args.host_frequency:command += ['--host-frequency', '1']
        run = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True, timeout=120)
        report = json.loads(path.read_text())
        if (run.returncode or not report['passed'] or report['requestedFactors'] != [0] or
                report['hashes']['dll'] != build['dllSha256'] or report['hashes']['core'] != life['coreSha256']):
            raise ValueError('functional run failed: ' + str(path))
        finishes = re.findall(r'\[LQEMU_FINISH\] owned=(\d+) retained=(\d+)', report['coreLog'])
        slices = re.findall(r'\[LQEMU_OWNED\] detached owner=\d+ slices=(\d+)', report['coreLog'])
        if case == 'native':
            if finishes or slices:raise ValueError('native control unexpectedly enabled the owned runner')
        elif len(finishes) != 1 or len(slices) != 1 or finishes[0] != (
                ('0', slices[0]) if old_pipeline else (slices[0], '0')):
            raise ValueError('finish control did not consume exactly one finish per owned slice')
        idles = re.findall(r'\[LQEMU_IDLE\] owned=(\d+) retained=(\d+)', report['coreLog'])
        if case != 'native' and (len(idles) != 1 or
                (not old_pipeline and (int(idles[0][0]) == 0 or idles[0][1] != '0')) or
                (old_pipeline and (idles[0][0] != '0' or int(idles[0][1]) == 0))):
            raise ValueError('idle control was not exercised')
        rearm = re.findall(r'\[LQEMU_REARM\] bounded=(\d+) exits=(\d+) retracted=(\d+)', report['coreLog'])
        if case != 'native':
            if len(rearm) != 1:raise ValueError('rearm path diagnostics missing')
            bounded, exits, removed = map(int,rearm[0])
            if ((case == 'owned' and (bounded == 0 or removed == 0)) or
                    (case == 'retained' and (bounded != 0 or exits == 0 or removed != 0))):
                raise ValueError('rearm comparison control not exercised')
            consumed = re.findall(r'\[LQEMU_OWNER_REARM\] consumed=(\d+)',report['coreLog'])
            if len(consumed)!=1 or (case=='owned' and int(consumed[0])==0) or (case=='retained' and int(consumed[0])!=0):
                raise ValueError('owner rearm notification routing not exercised')
        if args.owner_cpu is not None and (report['hostObserver']['pinnedCpu'] != args.owner_cpu or
                report['hostObserverCleanup'] != dict(stopped=True,affinityRestored=True)):
            raise ValueError('benchmark owner affinity was not applied/restored')
        rate = report['runs'][0]['mcuRate']
        rows.append(dict(case=case, rate=rate, report=str(path), sha256=sha(path), command=command,
                         environment={k: v for k, v in env.items() if k.startswith('LASECSIMUL_')}))
        print(f'{i} {case}: {rate:.4f}x', flush=True)
        index.write_text(json.dumps(dict(complete=False, runs=rows), indent=2) + '\n')
    if (sha(core) != life['coreSha256'] or sha(dist / 'lqemu-arm.dll') != build['dllSha256'] or
            sha(dist / 'qemu-system-arm.exe') != build['exeSha256'] or
            any(sha(ROOT / name) != digest for name, digest in build['ownSources'].items())):
        raise ValueError('producer/source changed during benchmark')
    medians = {case: median(r['rate'] for r in rows if r['case'] == case)
               for case in ('owned', 'native', 'retained')}
    resolved = medians['owned'] >= medians['native'] * .95
    result = dict(complete=True, passed=resolved, performanceRegressionResolved=resolved,
                  comparison=args.comparison, ownerCpu=args.owner_cpu,
                  functionalRunsPassed=True, runs=rows, medianRates=medians,
                  ownedVsNative=medians['owned'] / medians['native'],
                  ownedVsRetainedPipeline=medians['owned'] / medians['retained'],
                  toleranceFraction=.05, buildReportSha256=sha(args.build_report),
                  lifecycleReportSha256=sha(args.lifecycle_campaign), driverSha256=sha(Path(__file__)),
                  scope='IRQ100k free-running throughput on one STM32, same DLL and Core, '
                        f'three interleaved repetitions; retained uses the earlier {args.comparison} path. '
                        'Functional success does not pass a '
                        'performance shortfall. No production or whole-system speed acceptance.')
    index.write_text(json.dumps(result, indent=2) + '\n')
    print('IRQ regression resolved:', resolved, medians)
    return 0 if resolved else 1


if __name__ == '__main__':
    raise SystemExit(main())
