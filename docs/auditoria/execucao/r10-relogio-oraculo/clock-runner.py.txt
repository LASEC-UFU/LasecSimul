"""Exact integer oracle and paired clock-kernel measurements, GCC and MSVC.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import ctypes as ct
import json
import os
from pathlib import Path
import random
import re
import shutil
import statistics
import subprocess
import time

from test_service_api import ROOT, save, sha, vc_environment

NEVER = (1 << 63) - 1
MAX64 = (1 << 64) - 1


class Clock(ct.Structure):
    _fields_ = [('now', ct.c_int64), ('hz', ct.c_uint64),
                ('phase', ct.c_uint64), ('numerator', ct.c_uint64)]


BENCH = r'''
#include "lqemu/time.h"
uint64_t clock_bench(unsigned mode, unsigned count) {
    LqClock clock = {137, 16000000, 0, 1000000000000ULL};
    uint64_t sum = 0;
    for (unsigned i = 0; i < count; ++i) {
        clock.phase = i % 16000000;
        if (mode == 0 || mode == 4) {
            LqClock next = clock;
            if (!lq_clock_advance(&next, mode == 0 ? 1 : 16)) return UINT64_MAX;
            sum += (uint64_t)next.now_ps + next.phase;
        } else if (mode == 1 || mode == 2) {
            sum += lq_clock_budget(&clock, clock.now_ps +
                (mode == 1 ? 62500 + i % 17 : INT64_C(1152921504606846976)));
        } else {
            LqTime edge = 0;
            if (!lq_clock_edge(&clock, 1, &edge)) return UINT64_MAX;
            sum += (uint64_t)edge;
        }
    }
    return sum;
}
'''


def oracle_cases(count):
    # Fixed seed, with explicit product/quotient/phase and overflow boundaries.
    rng = random.Random(0x10C100)
    limits = [0, 1, 2, (1 << 32) - 1, 1 << 32, (1 << 32) + 1,
              MAX64 // 1000000000000, MAX64 // 1000000000000 + 1, MAX64]
    for num, hz in [(1, 1), (10, 3), (1000000000000, 16000000),
                    (1000000000000, 12000000), ((1 << 32) - 1, 17),
                    (1 << 32, 17), (1000000000000000, 999999999999999)]:
        for phase in sorted({0, 1 if hz > 1 else 0, hz - 1}):
            for now in [0, 137, NEVER - 2, NEVER - 1]:
                for cycles in limits:
                    for deadline in [-1, now, min(NEVER, now + 1), NEVER - 1, NEVER]:
                        yield (now, hz, phase, num), cycles, deadline
    for i in range(count):
        num = rng.choice([1, (1 << 32) - 1, 1 << 32, 1000000000000,
                          1000000000000000, rng.randrange(1, 1000000000000001)])
        hz = rng.randrange(1, num + 1)
        now = rng.choice([0, rng.randrange(NEVER), NEVER - rng.randrange(1, 1000)])
        phase = rng.randrange(hz)
        cycles = rng.choice(limits + [rng.randrange(1 << 64), rng.randrange(1000)])
        deadline = rng.choice([-1, now, NEVER, rng.randrange(NEVER),
                               min(NEVER - 1, now + rng.randrange(1, 1000000))])
        if i % 19 == 0:
            # Invalid state must reject without changing output/state.
            invalid = i // 19 % 6
            if invalid == 0: now = -1
            if invalid == 1: now = NEVER
            if invalid == 2: hz = 0
            if invalid == 3: hz = num + 1
            if invalid == 4: phase = hz
            if invalid == 5: num = 1000000000000001
        yield (now, hz, phase, num), cycles, deadline


def check(lib, cases):
    total = 0
    for state, cycles, deadline in cases:
        now, hz, phase, num = state
        valid = 0 <= now < NEVER and 0 < hz <= num <= 1000000000000000 and phase < hz
        advanced = state
        if valid:
            ps, remainder = divmod(cycles * num + phase, hz)
            fits = now + ps < NEVER
            if fits: advanced = (now + ps, hz, remainder, num)
        else: fits = False
        clock = Clock(*state)
        assert bool(lib.lq_clock_advance(ct.byref(clock), cycles)) == fits, ('advance', state, cycles)
        assert tuple(getattr(clock, n) for n, _ in Clock._fields_) == advanced, ('advance-state', state, cycles, advanced)
        clock = Clock(*state); edge = ct.c_int64(99)
        edge_ok = fits and advanced[0] + (advanced[2] != 0) < NEVER
        assert bool(lib.lq_clock_edge(ct.byref(clock), cycles, ct.byref(edge))) == edge_ok
        assert edge.value == (advanced[0] + (advanced[2] != 0) if edge_ok else 99)
        assert tuple(getattr(clock, n) for n, _ in Clock._fields_) == state
        for name, rounding in [('lq_clock_budget', 0), ('lq_clock_budget_before', -1), ('lq_clock_cycles_to', 1)]:
            expected = 0
            if valid and now < deadline < NEVER:
                # Independent arbitrary-precision subtraction before division.
                delta = (deadline - now) * hz - phase
                expected = ((delta + num - 1) // num if rounding > 0 else
                            max(0, (delta - (rounding < 0)) // num))
            assert getattr(lib, name)(ct.byref(clock), deadline) == expected, (name, state, deadline)
        total += 1
    return total


def load(path):
    lib = ct.CDLL(str(path))
    lib.lq_clock_advance.argtypes = [ct.POINTER(Clock), ct.c_uint64]; lib.lq_clock_advance.restype = ct.c_bool
    lib.lq_clock_edge.argtypes = [ct.POINTER(Clock), ct.c_uint64, ct.POINTER(ct.c_int64)]; lib.lq_clock_edge.restype = ct.c_bool
    for name in ['lq_clock_budget', 'lq_clock_budget_before', 'lq_clock_cycles_to']:
        getattr(lib, name).argtypes = [ct.POINTER(Clock), ct.c_int64]; getattr(lib, name).restype = ct.c_uint64
    lib.clock_bench.argtypes = [ct.c_uint, ct.c_uint]; lib.clock_bench.restype = ct.c_uint64
    return lib


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--baseline-ref', required=True, help='Full immutable git commit')
    p.add_argument('--candidate-source', type=Path, help='Private experiment; defaults to the production clock source')
    p.add_argument('--cases', type=int, default=50000)
    a = p.parse_args()
    assert re.fullmatch('[0-9a-f]{40}', a.baseline_ref) and a.cases >= 50000
    out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    source = a.candidate_source.resolve() if a.candidate_source else ROOT / 'engine/core/src/time.c'
    header = ROOT / 'engine/core/include/lqemu/time.h'
    inputs = {str(f): sha(f) for f in [source, header, Path(__file__).resolve()]}
    old = subprocess.check_output(['git', 'show', a.baseline_ref + ':engine/core/src/time.c'], cwd=ROOT)
    baseline = out / 'baseline-time.c'; baseline.write_bytes(old)
    candidate = out / 'candidate-time.c'; candidate.write_bytes(source.read_bytes())
    frozen_header = out / 'include/lqemu/time.h'; frozen_header.parent.mkdir(parents=True)
    frozen_header.write_bytes(header.read_bytes())
    bench = out / 'bench.c'; bench.write_text(BENCH, encoding='utf-8')
    exports = out / 'clock.def'
    exports.write_text('EXPORTS\n' + '\n'.join(['clock_bench', 'lq_clock_advance', 'lq_clock_edge',
                       'lq_clock_budget', 'lq_clock_budget_before', 'lq_clock_cycles_to']) + '\n', encoding='ascii')
    env = vc_environment(); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    tools = {}; commands = []; artifacts = {}; rows = []; validations = []
    cases = list(oracle_cases(a.cases))
    mutations = [
        ('invalid-zero', '    if (!valid(c)) return false;\n', '    if (!cycles) return true;\n    if (!valid(c)) return false;\n'),
        ('strict-budget', 'return q - 1;', 'return q;'),
        ('wide-product', 'if (!b || a <= UINT64_MAX / b)', 'if (true)'),
        ('phase-carry', 'if (phase >= c->hz)', 'if (phase > c->hz)'),
    ]
    controls = []
    for compiler in ['gcc', 'msvc']:
        cc = shutil.which('gcc' if compiler == 'gcc' else 'cl', path=env['PATH']); assert cc
        tools[cc] = sha(cc); loaded = {}
        variants = [('before', baseline), ('after', candidate)]
        for name, anchor, replacement in mutations:
            text = candidate.read_text(encoding='utf-8'); assert text.count(anchor) == 1, name
            mutant = out / (name + '.c'); mutant.write_text(text.replace(anchor, replacement), encoding='utf-8')
            variants.append((name, mutant))
        for label, src in variants:
            folder = out / (compiler + '-' + label); folder.mkdir()
            dll = folder / 'clock.dll'
            if compiler == 'gcc':
                cmd = [cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-shared',
                       '-I' + str(frozen_header.parents[1]), str(src), str(bench), str(exports), '-o', str(dll)]
            else:
                cmd = [cc, '/nologo', '/std:c11', '/O2', '/MD', '/W4', '/WX', '/LD',
                       '/I' + str(frozen_header.parents[1]), str(src), str(bench), '/Fo' + str(folder) + '/',
                       '/Fe' + str(dll), '/link', '/DEF:' + str(exports)]
            with (folder / 'build.log').open('wb') as log:
                result = subprocess.run(cmd, env=env, cwd=folder, stdout=log, stderr=subprocess.STDOUT, timeout=90)
            commands.append(dict(command=cmd, returncode=result.returncode)); save(out / 'commands.json', commands)
            assert result.returncode == 0, folder
            lib = load(dll)
            artifacts[str(dll)] = sha(dll)
            if label not in ['before', 'after']:
                try: check(lib, cases)
                except AssertionError as error:
                    controls.append(dict(compiler=compiler, name=label, detected=True, evidence=str(error)))
                else: raise AssertionError(('undetected control', compiler, label))
                continue
            validations.append(dict(compiler=compiler, variant=label, passed=True, cases=check(lib, cases), operationsPerCase=5))
            loaded[label] = lib
        # Pin only this diagnostic thread, then restore its original mask.
        kernel = ct.WinDLL('kernel32', use_last_error=True)
        kernel.GetCurrentThread.restype = ct.c_void_p
        kernel.SetThreadAffinityMask.argtypes = [ct.c_void_p, ct.c_size_t]
        kernel.SetThreadAffinityMask.restype = ct.c_size_t
        owner = kernel.GetCurrentThread(); mask = 1 << 4
        assert os.cpu_count() > 4
        previous = kernel.SetThreadAffinityMask(owner, mask); assert previous
        try:
            for repeat in range(7):
                for mode, name in enumerate(['advance-1', 'budget-small', 'budget-wide', 'edge-1', 'advance-16']):
                    checksums = []
                    for label in (['before', 'after'] if repeat % 2 == 0 else ['after', 'before']):
                        n = 50000 if mode == 2 else 2000000
                        loaded[label].clock_bench(mode, 1000)
                        start = time.perf_counter_ns(); checksum = loaded[label].clock_bench(mode, n)
                        elapsed = time.perf_counter_ns() - start
                        checksums.append(checksum)
                        rows.append(dict(compiler=compiler, repeat=repeat, variant=label, mode=name,
                                         calls=n, nsPerCall=elapsed/n, checksum=checksum))
                    assert checksums[0] == checksums[1] != MAX64
        finally:
            assert kernel.SetThreadAffinityMask(owner, previous)
        save(out / 'runs.json', rows)
    for f, h in inputs.items(): assert sha(f) == h, f
    summary = {compiler: {name: {label: statistics.median(r['nsPerCall'] for r in rows if
               r['compiler'] == compiler and r['mode'] == name and r['variant'] == label)
               for label in ['before', 'after']} for name in sorted({r['mode'] for r in rows})}
               for compiler in ['gcc', 'msvc']}
    save(out / 'report.json', dict(passed=True, baselineRef=a.baseline_ref, baselineSourceSha256=sha(baseline),
         inputs=inputs, generated={str(f): sha(f) for f in [baseline, candidate, frozen_header, bench, exports,
                                   *[out / (name + '.c') for name, _, _ in mutations]]}, tools=tools,
         artifacts=artifacts, commands=commands, validations=validations, controls=controls, summary=summary, rows=rows,
         ownerCpu=4, affinityRestored=True,
         scope='clock kernels only; sequential wall timings; no IRQ/product throughput claim'))
    print(json.dumps(dict(passed=True, output=str(out), summary=summary)))


if __name__ == '__main__': main()
