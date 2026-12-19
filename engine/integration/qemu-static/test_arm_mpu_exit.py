"""Exercise actual M-profile MPU storage release and prerequisite controls.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('exe', 'reference-exe', 'output-prefix'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    flags = {'LASECSIMUL_QEMU_INPROC': 'fiber', 'LASECSIMUL_LQEMU_TRACE': '1',
             'LASECSIMUL_ESP32_TIMING': 'exact', 'LASECSIMUL_LQEMU_TRANSPORT_TRACE': '1',
             'LASECSIMUL_LQEMU_ARM_MPU_TRACE': '1'}
    for name in ('RCU_STOP', 'TCG_RELEASE', 'CPU_TCG_RELEASE', 'TCG_CONTEXT_RELEASE',
                 'CPU_WORK_SELFTEST', 'IO_CLEANUP', 'DRAIN_THROUGH_IO', 'DRAIN_THROUGH_IO_SELFTEST',
                 'TRANSPORT_RELEASE', 'TRANSPORT_RELEASE_SELFTEST', 'CPU_AS_RELEASE', 'CPU_UNREALIZE',
                 'ARM_MPU_RELEASE', 'ARM_MPU_SELFTEST'):
        flags['LASECSIMUL_LQEMU_' + name] = '1'
    for name in ('MEMORY', 'STORAGE', 'TLB', 'BITBAND'):
        flags['LASECSIMUL_LQEMU_' + name] = 'owned'
    report = {'passed': False, 'scope': 'PMSAv7 private tables only; CPU/devices/RAM/module retained',
              'fixtureSha256': sha(Path(__file__)), 'cases': []}
    try:
        for mode, disabled in [('released', None), ('reference', None), ('off', 'ARM_MPU_RELEASE'),
                               ('no-unrealize', 'CPU_UNREALIZE'), ('no-as', 'CPU_AS_RELEASE'),
                               ('no-rcu', 'RCU_STOP'), ('no-code', 'TCG_RELEASE'),
                               ('no-cpu', 'CPU_TCG_RELEASE'), ('no-protocol', 'DRAIN_THROUGH_IO'),
                               ('no-io', 'IO_CLEANUP')]:
            selected = dict(flags)
            if disabled:
                selected['LASECSIMUL_LQEMU_' + disabled] = '0'
            exe = args.reference_exe if mode == 'reference' else args.exe
            output = Path(str(args.output_prefix) + mode + '.json')
            fixture = 'engine/benchmarks/lib/stm32-stop-protocol.mjs'
            options = ['--expect-probes', '1']
            if mode not in ('released', 'reference', 'off'):
                fixture = 'engine/benchmarks/lib/stm32-transport-release.mjs'
                selected['LASECSIMUL_LQEMU_TRANSPORT_RELEASE'] = '0'
                options = ['--python', sys.executable, '--expect-released', '0', '--expect-log',
                           'ARM MPU storage retained cpus=1 knownBytes=96 supported=1']
            subprocess.run(['node', fixture, '--qemu-arm', str(exe.resolve()), '--rodadas', '6',
                            *options, '--saida', str(output)], cwd=ROOT,
                           env=dict(os.environ, **selected), check=True, timeout=180)
            result = json.loads(output.read_text(encoding='utf-8'))
            if not result['passed']:
                raise ValueError('runtime fixture failed: ' + mode)
            logs = result.get('stoppedLogs') or [item['logs'] for item in result['instances']]
            if len(logs) != (8 if mode in ('released', 'reference', 'off') else 7):
                raise ValueError('reload coverage differs: ' + mode)
            for log in logs:
                released = 'ARM MPU storage released cpus=1 bytes=96 remaining=0; CPU objects retained'
                if mode == 'released':
                    markers = ['RCU callbacks drained and thread joined; pending=0', released,
                               'ARM MPU repeated cleanup selftest passed', 'CPU registrations quiescent']
                    positions = [log.find(marker) for marker in markers]
                    if any(log.count(marker) != 1 for marker in markers) or positions != sorted(positions):
                        raise ValueError('MPU release/RCU order differs')
                elif 'ARM MPU storage released' in log:
                    raise ValueError('unexpected MPU release: ' + mode)
                elif mode != 'reference' and 'ARM MPU storage retained cpus=1 knownBytes=96 supported=1' not in log:
                    raise ValueError('actual retained pointers were not observed: ' + mode)
            report['cases'].append({'mode': mode, 'environment': selected, 'fixture': fixture,
                                    'report': str(output.resolve()), 'reportSha256': sha(output),
                                    'instances': len(logs)})
            print('ARM MPU ' + mode + ' passed', flush=True)
        report['passed'] = True
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        Path(str(args.output_prefix) + 'contracts.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
