"""Compile the actual publication functions with a controlled storage harness.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from test_service_api import ROOT, save, sha, vc_environment


def body(text):
    start = text.index('int lq_tcg_clock_publish_completed_single(')
    end = text.index('\nint lq_tcg_clock_restore(', start)
    return text[start:end]


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--baseline-ref', required=True)
    a = p.parse_args(); assert re.fullmatch('[0-9a-f]{40}', a.baseline_ref)
    out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    source = ROOT / 'engine/cpu/tcg/clock_restore.inc'; harness = ROOT / 'engine/tests/clock_publication_test.c'
    clock = ROOT / 'engine/core/src/time.c'; header = ROOT / 'engine/core/include/lqemu/time.h'
    inputs = {str(f): sha(f) for f in [source, harness, clock, header, Path(__file__).resolve()]}
    old = subprocess.check_output(['git', 'show', a.baseline_ref + ':engine/cpu/tcg/clock_restore.inc'], cwd=ROOT).decode()
    reference = body(old).replace('lq_tcg_clock_publish_completed_single', 'publish_reference', 1)
    candidate = body(source.read_text()).replace('lq_tcg_clock_publish_completed_single', 'publish_candidate', 1)
    controls = [
        ('before-capture', candidate.replace('    LqTcgClockSample current;', '    if (!cpu) return 0;\n    LqTcgClockSample current;', 1)),
        ('topology', candidate.replace('    if (first_cpu != cpu || CPU_NEXT(cpu)) return -ENOTSUP;\n', '', 1)),
        ('fraction', candidate.replace('lq_clock_compare(&current.own, &current.global) <= 0', 'current.own.now_ps <= current.global.now_ps', 1)),
        ('direction', candidate.replace('<= 0', '>= 0', 1)),
        ('legacy-fraction', candidate.replace('current.legacy_own_ns <= current.legacy_global_ns',
                            '(int64_t)current.legacy_own_ns <= (int64_t)current.legacy_global_ns', 1)),
    ]
    assert all(text != candidate for _, text in controls)
    env = vc_environment(); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    commands = []; generated = {}; artifacts = {}; results = []; tools = {}
    for compiler in ['gcc', 'msvc']:
        cc = shutil.which('gcc' if compiler == 'gcc' else 'cl', path=env['PATH']); assert cc; tools[cc] = sha(cc)
        for name, text in [('positive', candidate), *controls]:
            folder = out / (compiler + '-' + name); folder.mkdir(); inc = folder / 'publication-bodies.inc'
            inc.write_bytes((reference + '\n' + text).encode()); generated[str(inc)] = sha(inc); exe = folder / 'publication.exe'
            if compiler == 'gcc':
                cmd = [cc, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I' + str(folder),
                       '-I' + str(header.parents[1]), str(harness), str(clock), '-o', str(exe)]
            else:
                cmd = [cc, '/nologo', '/std:c11', '/O2', '/W4', '/WX', '/I' + str(folder),
                       '/I' + str(header.parents[1]), str(harness), str(clock), '/Fo' + str(folder) + '/', '/Fe' + str(exe)]
            with (folder / 'build.log').open('wb') as log:
                r = subprocess.run(cmd, env=env, cwd=folder, stdout=log, stderr=subprocess.STDOUT, timeout=60)
            commands.append(dict(name=compiler + '-' + name + '-build', command=cmd, returncode=r.returncode)); save(out / 'commands.json', commands)
            assert r.returncode == 0, folder
            with (folder / 'run.log').open('wb') as log:
                r = subprocess.run([str(exe)], env=env, cwd=folder, stdout=log, stderr=subprocess.STDOUT, timeout=60)
            text = (folder / 'run.log').read_text(); expected = 0 if name == 'positive' else 1
            assert r.returncode == expected, (folder, r.returncode, expected)
            if name == 'positive': assert 'ClockPublication cases=225000 capture=1 state=exact noopWrites=0' in text
            else: assert re.search(r'\d+: ', text), (folder, text)
            results.append(dict(compiler=compiler, case=name, returncode=r.returncode, expected=expected, passed=True, log=text))
            artifacts[str(exe)] = sha(exe)
    for f, h in {**inputs, **generated, **artifacts, **tools}.items(): assert sha(f) == h, f
    save(out / 'report.json', dict(passed=True, baselineRef=a.baseline_ref, inputs=inputs, generated=generated,
         tools=tools, artifacts=artifacts, commands=commands, results=results, positiveCasesPerCompiler=225000,
         negativeControls=10, scope='Source-extracted publication with stubbed capture/storage/locks; native owner and concurrency require integration tests'))
    print(json.dumps(dict(passed=True, output=str(out), positiveCasesPerCompiler=225000, controls=10)))


if __name__ == '__main__': main()
