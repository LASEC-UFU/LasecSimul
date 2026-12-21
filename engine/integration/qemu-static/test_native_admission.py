#!/usr/bin/env python3
"""Exercise late native capture admission using a fresh real MCU per case."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('qemu', 'dist', 'test', 'firmware'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--only-one', action='store_true')
    args = parser.parse_args()
    dist = args.dist.resolve()
    dist.mkdir(parents=True, exist_ok=False)
    paths = [p for folder in ('core/src', 'core/include', 'core/test', 'test/core')
             for p in (ROOT / folder).rglob('*') if p.is_file()]
    paths += [Path(__file__).resolve(), ROOT / 'core/CMakeLists.txt']
    sources = {str(p.relative_to(ROOT)): sha(p) for p in paths}
    (dist / 'sources.json').write_text(json.dumps(sources, indent=2))
    with zipfile.ZipFile(dist / 'sources.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
        for path in paths:
            archive.write(path, str(path.relative_to(ROOT)))
    adapter = ROOT / 'mcu-adapters/st-stm32f405/build/win-x64/adapter.dll'
    fixed = {str(p.resolve()): sha(p) for p in
             (args.qemu, args.qemu.with_name('lqemu-arm.dll'), args.test, args.firmware, adapter)}
    shutil.copy2(args.test, dist / args.test.name)
    test = dist / args.test.name
    runs = []
    failure = None
    try:
        choices = [(1, False)] if args.only_one else [(f, False) for f in (1, 1.5, 2, 2.5, 3, 0)] + [(1, True)]
        for clock in (('rational',) if args.only_one else ('legacy', 'rational')):
            for factor, dynamic in choices:
                label = f'{clock}-{factor:g}-{int(dynamic)}'
                capture = dist / label
                env = dict(os.environ, LASECSIMUL_QEMU_INPROC='fiber', LASECSIMUL_ESP32_TIMING='exact',
                           LASECSIMUL_MCU_TRANSPORT='VNEXT_B', LASECSIMUL_NETWORK_MODE='disabled',
                           LASECSIMUL_LQEMU_CLOCK=clock, LASECSIMUL_LQEMU_TRACE='1',
                           LASECSIMUL_TEST_CAPTURE_ADMISSION='1', LASECSIMUL_TEST_CAPTURE_ADMISSION_DIR=str(capture),
                           LASECSIMUL_TEST_MIXED_MCU_RATE=str(factor),
                           LASECSIMUL_TEST_MIXED_MCU_DYNAMIC=str(int(dynamic)),
                           LASECSIMUL_TEST_MIXED_MCU_ADAPTER=str(adapter),
                           LASECSIMUL_TEST_MIXED_MCU_QEMU=str(args.qemu.resolve()),
                           LASECSIMUL_TEST_MIXED_MCU_FIRMWARE=str(args.firmware.resolve()))
                result = subprocess.run([str(test)], cwd=ROOT, env=env, capture_output=True, timeout=90)
                (dist / (label + '.stdout.log')).write_bytes(result.stdout)
                (dist / (label + '.stderr.log')).write_bytes(result.stderr)
                text = (result.stdout + result.stderr).decode('utf-8', errors='replace')
                pending = re.search(r'CAPTURE_ADMISSION_PENDING .*registered=(\d+) required=(\d+) latest=(\d+) oldGrant=(\d+) reduced=(\d+)', text)
                done = re.search(r'CAPTURE_ADMISSION_DONE .*firstHold=(\d+) final=(\d+) first=(\d+) rows=(\d+) required=(\d+) clock=(\w+) sha=([0-9a-f]{64}) pending=1 stopped=1 readers=1', text)
                record = dict(label=label, returncode=result.returncode, passed=False)
                runs.append(record)
                assert result.returncode == 0 and pending and done, label + ': native checks failed'
                registered, required, latest, old_grant, reduced = map(int, pending.groups())
                held, final, first, rows, admitted = map(int, done.groups()[:5])
                assert required > latest + 1023 * 125 and old_grant > reduced
                assert admitted >= required and first >= registered and final - held == 1023 * 125
                raw = (capture / 'logic.bin').read_bytes()
                assert raw == (capture / 'logic-slow.bin').read_bytes()
                assert rows == 2047 and len(raw) == rows * 16 and sha(capture / 'logic.bin') == done[7]
                assert done[6] == clock
                for i, values in enumerate(struct.iter_unpack('<Q8B', raw)):
                    assert values == (first + i * 125, 1, 1, 1, 1, 1, 1, 1, 1)
                assert first + (rows - 1) * 125 == final
                record.update(passed=True, rows=rows, registered=registered, required=required,
                              admitted=admitted, first=first, final=final,
                              files={p.name: sha(p) for p in capture.iterdir() if p.is_file()})
                print(label + ' passed', flush=True)
    except Exception as error:
        failure = f'{type(error).__name__}: {error}'
    unchanged = all(sha(ROOT / name) == digest for name, digest in sources.items())
    fixed_unchanged = all(sha(Path(name)) == digest for name, digest in fixed.items())
    report = dict(passed=not failure and unchanged and fixed_unchanged, full_matrix=not args.only_one,
                  failure=failure, sources_unchanged=unchanged, binaries_unchanged=fixed_unchanged,
                  binaries=fixed, runs=runs)
    (dist / 'report.json').write_text(json.dumps(report, indent=2))
    print(json.dumps(report, indent=2))
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
