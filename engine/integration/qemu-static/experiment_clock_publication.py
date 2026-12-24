"""Paired private-provider experiment: avoid a clock publication with no change.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import statistics
import subprocess

from test_service_api import ROOT, save, sha
from test_context_retirement import verify


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ['native-manifest', 'benchmark', 'output']:
        p.add_argument('--' + name, type=Path, required=True)
    p.add_argument('--candidate-manifest', type=Path, help='Compare accepted full providers without compiling')
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    base = json.loads(a.native_manifest.read_text()); assert base['passed']; verify(base)
    bench = json.loads((a.benchmark / 'report.json').read_text()); assert bench['passed']
    assert bench['providerSha256'] == base['providerSha256']
    inputs = json.loads((a.benchmark / 'inputs.json').read_text())
    inputs.update({str(f.resolve()): sha(f) for f in [a.native_manifest, a.benchmark / 'report.json', Path(__file__)]})
    exe = a.benchmark / 'benchmark.exe'; assert sha(exe) == bench['binarySha256']; inputs[str(exe.resolve())] = sha(exe)
    row = next(x for x in base['commands'] if any(v.endswith('clock-composed.c') for v in x['command']))
    composed = Path(row['command'][row['command'].index('-c') + 1])
    restore = ROOT / 'engine/cpu/tcg/clock_restore.inc'; inputs[str(restore)] = sha(restore)
    original = composed.read_text(encoding='utf-8')
    match = re.findall(r'#include "([^\"]*clock_restore.inc)"', original); assert len(match) == 1
    before_text = Path(match[0]).read_text(encoding='utf-8')
    anchor = '    if (first_cpu != cpu || CPU_NEXT(cpu)) return -ENOTSUP;\n'
    change = anchor + '''    /* Capture and single-owner validation still run before this no-op. */
    if (current.mode == LQ_TCG_CLOCK_RATIONAL) {
        if (lq_clock_compare(&current.own, &current.global) <= 0) return 0;
    } else if (current.legacy_own_ns <= current.legacy_global_ns) return 0;
'''
    assert before_text.count(anchor) == 1
    candidate_text = before_text.replace(anchor, change)
    assert restore.read_text(encoding='utf-8') in [before_text, candidate_text]
    candidate_build = None
    if a.candidate_manifest:
        candidate_build = json.loads(a.candidate_manifest.read_text()); assert candidate_build['passed']; verify(candidate_build)
        inputs[str(a.candidate_manifest.resolve())] = sha(a.candidate_manifest)
        assert restore.read_text(encoding='utf-8') == candidate_text
        bound = [v for group in ['sourceHashes', 'dependencyHashes'] for k, v in candidate_build[group].items() if Path(k).name == 'clock_restore.inc']
        assert bound and set(bound) == {sha(restore)}
    commands = []; artifacts = {}; generated = {}; providers = {}
    env = dict(os.environ); env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;' + env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='0')

    def run(name, cmd, cwd=ROOT):
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(cmd, env=env, cwd=cwd, stdout=log, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=cmd, cwd=str(cwd), returncode=result.returncode)); save(out / 'commands.json', commands)
        assert result.returncode == 0, name
        return (out / (name + '.log')).read_text(encoding='utf-8', errors='replace')

    for label in ['before', 'candidate']:
        folder = out / label; folder.mkdir(); inc = folder / 'clock_restore.inc'
        inc.write_bytes((before_text if label == 'before' else candidate_text).encode())
        src = folder / 'clock-composed.c'; src.write_bytes(original.replace(match[0], inc.as_posix()).encode())
        generated.update({str(f): sha(f) for f in [inc, src]})
        if candidate_build:
            dll = Path(base['provider'] if label == 'before' else candidate_build['provider'])
            providers[label] = dll; artifacts[str(dll)] = sha(dll)
            continue
        cmd = row['command'][:]; cmd[cmd.index('-c') + 1] = str(src); obj = folder / 'clock.obj'
        for flag, value in [('-o', str(obj)), ('-MF', str(obj) + '.d'), ('-MQ', str(obj))]: cmd[cmd.index(flag) + 1] = value
        run(label + '-compile', cmd, row['cwd']); artifacts[str(obj)] = sha(obj)
        link = base['linkCommand'][:]; i = next(i for i, v in enumerate(link) if v.startswith('@'))
        objects = shlex.split(Path(link[i][1:]).read_text()); assert objects.count(row['output']) == 1
        rsp = folder / 'objects.rsp'; rsp.write_bytes(('\n'.join(shlex.quote(str(obj) if x == row['output'] else x) for x in objects) + '\n').encode())
        generated[str(rsp)] = sha(rsp); link[i] = '@' + str(rsp); dll = folder / 'provider.dll'; link[link.index('-o') + 1] = str(dll)
        link = [('-Wl,-Map,' + str(folder / 'provider.map')) if v.startswith('-Wl,-Map,') else v for v in link]
        run(label + '-link', link, base['commands'][0]['cwd']); artifacts[str(dll)] = sha(dll); providers[label] = dll
    template = next(x['command'] for x in json.loads((a.benchmark / 'commands.json').read_text()) if x['name'] == 'measured-0-100000')
    assert template[-2] == '0'
    rows = []
    for repeat in range(14):
        for label in (['before', 'candidate'] if repeat % 2 == 0 else ['candidate', 'before']):
            cmd = template[:]; cmd[1] = str(providers[label]); text = run(str(repeat) + '-' + label, cmd)
            r = json.loads(next(x.split('=', 1)[1] for x in text.splitlines() if x.startswith('checkedIrqBench=')))
            assert r['passed'] and r['interrupts'] == 10000 and r['affinityRestored'] and not r['profileEnabled']
            rows.append(dict(repeat=repeat, label=label, **r)); save(out / 'runs.json', rows)
    verify(base)
    if candidate_build: verify(candidate_build)
    for f, h in {**inputs, **generated, **artifacts}.items(): assert sha(f) == h, f
    summary = {str(block): {label: statistics.median(r['achievedFactor'] for r in rows if
               r['label'] == label and r['repeat'] // 7 == block) for label in providers} for block in [0, 1]}
    save(out / 'report.json', dict(passed=True, inputs=inputs, generated=generated, artifacts=artifacts, commands=commands,
         rows=rows, summary=summary, nativeUnitsRebuiltPerProvider=0 if candidate_build else 1,
         candidatePrebuilt=bool(candidate_build), nativeUnitsTotal=base['sourceUnits'],
         acceptedProviderUnchanged=True, grantsChanged=False, historicalRegressionResolved=False,
         scope='IRQ100k short paired runs; full provider comparison when candidatePrebuilt, otherwise private recompositions'))
    print(json.dumps(dict(passed=True, output=str(out), summary=summary)))


if __name__ == '__main__': main()
