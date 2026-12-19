"""Verify Core timing policy against the actual VNEXT-B control page and QEMU.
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


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--test-exe', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    adapter = ('win-x64/adapter.dll' if os.name == 'nt' else
               'macos-universal/adapter.dylib' if sys.platform == 'darwin' else 'linux-x64/adapter.so')
    report = {'passed': False, 'scope': 'Core policy and real ESP32 VNEXT-B control page; not firmware cycle accuracy',
              'cases': [], 'sources': {name: sha(ROOT / name) for name in (
                  'core/src/mcu/McuController.cpp', 'core/src/mcu/McuController.hpp',
                  'core/test/core/mcu/McuControllerRealQemuTest.cpp',
                  'core/src/mcu/qemu/VnextBAttachment.cpp')},
              'testExeSha256': sha(args.test_exe), 'collectorSha256': sha(Path(__file__)),
              'qemuSha256': sha(ROOT / ('devices/qemu-esp32/bin/qemu-system-xtensa' + ('.exe' if os.name == 'nt' else ''))),
              'adapterSha256': sha(ROOT / ('mcu-adapters/espressif-esp32/build/' + adapter))}
    try:
        # Child-only isolation; do not accidentally inherit a DLL/fiber or binary override.
        environment = {key: value for key, value in os.environ.items() if not key.startswith('LASECSIMUL_')}
        environment.update(LASECSIMUL_MCU_TRANSPORT='VNEXT_B', LASECSIMUL_ESP32_LOCKSTEP='1')
        for mode in (None, 'exact', 'invalid', 'realtime'):
            selected = dict(environment)
            if mode is not None:
                selected['LASECSIMUL_ESP32_TIMING'] = mode
            run = subprocess.run([str(args.test_exe.resolve())], cwd=ROOT, env=selected,
                                 capture_output=True, timeout=120)
            logs = (run.stdout + run.stderr).decode('utf-8', errors='replace')
            observed = ('OK: pagina compartilhada real permite dilatacao apenas com realtime explicito' in logs
                        and 'OK: Core publicou lockstep antes de ativar o QEMU real' in logs)
            passed = run.returncode == 0 and observed and 'PULADO:' not in logs
            report['cases'].append({'mode': mode or 'unset', 'expectedDilationBit': int(mode == 'realtime'),
                                    'passed': passed, 'returncode': run.returncode, 'controlPageObserved': observed, 'logs': logs})
            print(f'timing={mode or "unset"} passed={passed}', flush=True)
            if not passed:
                raise RuntimeError(f'timing policy case {mode or "unset"} failed')
        report['passed'] = True
    except Exception as error:
        report['error'] = str(error)
    finally:
        args.output.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
