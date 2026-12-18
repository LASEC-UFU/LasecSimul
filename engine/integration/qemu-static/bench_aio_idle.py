#!/usr/bin/env python3
"""Interleaved microbenchmark of the real Windows AIO socket fixture.
Not a full firmware/MCU speed benchmark. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import statistics
import subprocess
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('before', 'after', 'output'): parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--rounds', type=int, default=7)
    args = parser.parse_args()
    if args.rounds < 7: parser.error('at least seven interleaved rounds required')
    binaries = {key: {'path': str(path.resolve()), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
                for key, path in (('before', args.before), ('after', args.after))}
    runs = []
    for round in range(args.rounds):
        for version in ('before', 'after'):
            run = subprocess.run([binaries[version]['path']], capture_output=True, text=True, timeout=45)
            text = run.stdout + run.stderr
            timings = [float(value) for value in re.findall(r'ns_per_poll=([0-9.]+)', text)]
            passed = run.returncode == 0 and len(timings) == 7 and all(f'ok {case}:' in text for case in ('partial', 'removal', 'capacity', 'handles'))
            runs.append({'round': round, 'version': version, 'passed': passed, 'timings_ns': timings,
                         'median_ns': statistics.median(timings) if timings else None, 'output': text})
            print(f'{version} round {round}: {runs[-1]["median_ns"]} ns; passed={passed}')
    medians = {version: statistics.median(r['median_ns'] for r in runs if r['version'] == version and r['median_ns'] is not None)
               for version in binaries}
    result = {'scope': 'interleaved same-process AIO idle-poll microbenchmark; not proof of whole-system 3x speed',
              'passed': all(r['passed'] for r in runs), 'binaries': binaries, 'rounds': args.rounds,
              'medians_ns': medians, 'runs': runs}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print(medians)
    raise SystemExit(0 if result['passed'] else 1)
