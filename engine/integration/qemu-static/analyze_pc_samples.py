"""Resolve the test-only owner-thread PC samples against the measured DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess

sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('index', 'build-report', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    build = json.loads(args.build_report.read_text())
    dll = Path(build['dist']) / 'lqemu-arm.dll'
    if not build['passed'] or not build.get('pcSampling') or sha(dll) != build['dllSha256']:
        raise ValueError('measured sampler DLL identity differs')
    data = dll.read_bytes()
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0' or struct.unpack_from('<H', data, pe + 24)[0] != 0x20b:
        raise ValueError('PE32+ DLL required')
    image_base = struct.unpack_from('<Q', data, pe + 48)[0]
    results = []
    for row in json.loads(args.index.read_text())['runs']:
        path = Path(row['report'])
        if row['returncode'] or sha(path) != row['sha256']:
            raise ValueError('observation failed or changed')
        report = json.loads(path.read_text())
        if not report['passed'] or report['hashes']['dll'] != build['dllSha256']:
            raise ValueError('runtime producer differs')
        raw = report['coreLog']
        summary = re.findall(r'\[LQEMU_PC_SAMPLE\] total=(\d+) errors=(\d+)', raw)
        pcs = re.findall(r'\[LQEMU_PC\] image=(\S+) base=(\w+) pc=(\w+) count=(\d+)', raw)
        total = sum(int(count) for _, _, _, count in pcs)
        if summary != [(str(total), '0')] or total < 1000:
            raise ValueError('sampling failed, truncated or too short')
        images, functions, locations = Counter(), Counter(), Counter()
        addresses = []
        for image, base, pc, count in pcs:
            images[image] += int(count)
            if image == dll.name:
                addresses.append((image_base + int(pc, 16) - int(base, 16), int(count)))
        resolved = subprocess.run(['addr2line', '-f', '-C', '-e', str(dll)],
                                  input=''.join(f'{pc:x}\n' for pc, _ in addresses),
                                  capture_output=True, text=True, check=True).stdout.splitlines()
        if len(resolved) != 2 * len(addresses):
            raise ValueError('incomplete symbol resolution')
        for i, (_, count) in enumerate(addresses):
            function, location = resolved[2 * i:2 * i + 2]
            functions[function] += count
            locations[function + ' ' + location] += count
        results.append(dict(mode=row['mode'], total=total, images=dict(images.most_common()),
                            functions=dict(functions.most_common()), locations=dict(locations.most_common()),
                            reportSha256=sha(path)))
        print('mode', row['mode'], 'samples', total, 'images', images.most_common(4))
        print('functions', functions.most_common(16))
    args.output.write_text(json.dumps(dict(passed=True, results=results, indexSha256=sha(args.index),
        buildReportSha256=sha(args.build_report), analyzerSha256=sha(Path(__file__)),
        scope='Leaf-PC distribution on the simulation owner thread, including waits and Core work. '
              'Diagnostic suspension perturbs execution; not a speed acceptance or call-stack profile.'), indent=2) + '\n')


if __name__ == '__main__':
    main()
