"""Verify debug storage with real GDB-installed points and shutdown controls.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('exe', 'reference-exe', 'output-prefix'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    flags = {'LASECSIMUL_QEMU_INPROC': 'fiber', 'LASECSIMUL_ESP32_TIMING': 'exact',
             'LASECSIMUL_LQEMU_TRACE': '1', 'LASECSIMUL_LQEMU_CPU_DEBUG_TRACE': '1'}
    for name in ('RCU_STOP', 'TCG_RELEASE', 'CPU_TCG_RELEASE', 'TCG_CONTEXT_RELEASE',
                 'IO_CLEANUP', 'DRAIN_THROUGH_IO', 'TRANSPORT_RELEASE', 'CPU_AS_RELEASE',
                 'CPU_UNREALIZE', 'ARM_MPU_RELEASE', 'CPU_DEBUG_RELEASE', 'CPU_DEBUG_SELFTEST'):
        flags['LASECSIMUL_LQEMU_'+name] = '1'
    driver = {'passed': False, 'fixtureSha256': sha(Path(__file__)), 'cases': []}
    try:
        for mode, disabled in [('released', None), ('normal', 'CPU_DEBUG_SELFTEST'),
                               ('reference', None), ('off', 'CPU_DEBUG_RELEASE'),
                               ('no-protocol', 'DRAIN_THROUGH_IO'), ('no-io', 'IO_CLEANUP')]:
            selected = dict(flags)
            if disabled:
                selected['LASECSIMUL_LQEMU_'+disabled] = '0'
            exe = args.reference_exe if mode == 'reference' else args.exe
            output = Path(str(args.output_prefix)+mode+'.json')
            subprocess.run(['node', 'engine/benchmarks/lib/stm32-debug-exit.mjs', '--qemu-arm', str(exe.resolve()),
                            '--rodadas', '6', '--expect-retired', '1' if mode in ('released', 'normal') else '0',
                            '--expect-trace', '0' if mode == 'reference' else '1', '--saida', str(output)],
                           cwd=ROOT, env=dict(os.environ, **selected), check=True, timeout=180)
            report = json.loads(output.read_text(encoding='utf-8'))
            if not report['passed'] or report['rounds'] != 6 or len(report['instances']) != 6:
                raise ValueError('CPU debug lifecycle coverage failed: '+mode)
            driver['cases'].append({'mode': mode, 'environment': selected,
                                    'report': str(output.resolve()), 'reportSha256': sha(output)})
            print('CPU debug '+mode+' passed', flush=True)
        owner_flags = dict(flags)
        for name in ('CPU_WORK_SELFTEST', 'DRAIN_THROUGH_IO_SELFTEST'):
            owner_flags['LASECSIMUL_LQEMU_'+name] = '1'
        output = Path(str(args.output_prefix)+'owner-paths.json')
        subprocess.run(['node', 'engine/benchmarks/lib/stm32-stop-protocol.mjs', '--qemu-arm', str(args.exe.resolve()),
                        '--rodadas', '2', '--expect-probes', '1', '--saida', str(output)],
                       cwd=ROOT, env=dict(os.environ, **owner_flags), check=True, timeout=180)
        report = json.loads(output.read_text(encoding='utf-8'))
        if not report['passed'] or report['initialTimesNs'] != [0, 0] or len(report['stoppedLogs']) != 4:
            raise ValueError('unexecuted/paused/running debug owner coverage failed')
        driver['ownerPaths'] = {'report': str(output.resolve()), 'reportSha256': sha(output), 'environment': owner_flags}
        driver['passed'] = True
    except Exception as error:
        driver['error'] = str(error)
        raise
    finally:
        Path(str(args.output_prefix)+'contracts.json').write_text(json.dumps(driver, indent=2)+'\n', encoding='utf-8')


if __name__ == '__main__':
    main()
