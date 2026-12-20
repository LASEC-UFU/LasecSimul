"""Bounded event-slice budget: exact integer oracle and old-path comparison.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import random
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    maximum = (1 << 63) - 2
    vectors = []
    for period, hz in [(1, 1), (10**12, 168000000), (10**12, 16000000),
                       (10**15, 1), (10**15, 10**15 - 1), (1001, 1000)]:
        for now in [0, 1, maximum // 2, maximum - 62500, maximum - 1, maximum]:
            for phase in sorted({0, hz // 2, hz - 1}):
                for candidate in [0, 1, 2, 16, 65535, 65536, (1 << 64) - 1]:
                    vectors.append((now, period, hz, phase, candidate))
    rng = random.Random(20261220)
    for _ in range(5000):
        hz = rng.randint(1, 10**15)
        vectors.append((rng.randint(0, maximum), rng.randint(hz, 10**15), hz,
                        rng.randrange(hz), rng.choice([0, 1, 16, 65536, rng.getrandbits(64)])))
    command = ['cc', '-O2', '-std=c11', '-I' + str(ROOT / 'engine/core/include'),
               '-I' + str(ROOT / 'engine/cpu/tcg'),
               str(ROOT / 'engine/core/src/time.c'), str(Path(__file__).with_name('event-budget-test.c'))]
    with tempfile.TemporaryDirectory(prefix='lq-event-budget-') as work:
        exe = Path(work) / 'budget.exe'
        subprocess.run(command + ['-o', str(exe)], check=True, capture_output=True, text=True)
        run = subprocess.run([str(exe)], input=''.join(' '.join(map(str, v)) + '\n' for v in vectors),
                             capture_output=True, text=True, timeout=60)
        rows = [tuple(map(int, row.split())) for row in run.stdout.splitlines()]
        failures = []
        for v, row in zip(vectors, rows):
            now, period, hz, phase, candidate = v
            capacity = max(0, ((maximum - now) * hz - phase) // period)
            expected = (min(candidate, capacity), int(capacity > 0)) * 2
            if row != expected:
                failures.append(dict(vector=v, actual=row, expected=expected))
        result = dict(passed=run.returncode == 0 and len(rows) == len(vectors) and not failures,
                      vectors=len(vectors), failures=failures, returncode=run.returncode,
                      benchmark=run.stderr, vectorsSha256=hashlib.sha256(json.dumps(vectors).encode()).hexdigest(),
                      executableSha256=sha(exe), command=command + ['-o', str(exe)],
                      compilerSha256=sha(Path(shutil.which('cc'))),
                      sources={str(p.relative_to(ROOT)): sha(p) for p in [
                          ROOT / 'engine/core/src/time.c', ROOT / 'engine/core/include/lqemu/time.h',
                          ROOT / 'engine/cpu/tcg/event_budget.h', Path(__file__),
                          Path(__file__).with_name('event-budget-test.c')]},
                      scope='Exact bounded budget and exhaustion witness, boundary/fraction/zero/wide candidates. '
                            'Pure clock arithmetic only; microbenchmark is not whole-system speed acceptance.')
    args.output.write_text(json.dumps(result, indent=2) + '\n')
    print('event budget:', result['passed'], len(vectors), run.stderr.strip())
    return 0 if result['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
