"""Replay accepted HAL traces with new native DLL and verified current Core objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from test_service_api import ROOT, save, sha, vc_environment
from test_context_retirement import verify as verify_native


def extract(path):
    text = path.read_text(encoding='utf-8', errors='replace')
    assert 'quarantined' not in text and 'shutdown failed' not in text
    return [line for line in text.splitlines() if line.startswith(('ioRam=', 'ioEdges=', 'ioWrites=', 'ioReads=',
            'ioIrqs=', 'ioClock=', 'ioInvalidations=', 'halRam=', 'halEdges=', 'halWrites=', 'halControl=', 'halClock=', 'Checked '))]


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ['core-manifest', 'baseline', 'native-manifest', 'output']:
        p.add_argument('--' + name, type=Path, required=True)
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    core = json.loads(a.core_manifest.read_text()); native = json.loads(a.native_manifest.read_text())
    baseline = json.loads((a.baseline / 'report.json').read_text())
    assert core['passed'] and native['passed'] and baseline['passed']
    assert all(group in core for group in ('inputs', 'protected', 'artifacts'))
    verify_native(native)
    library = Path(native['provider']); assert sha(library) == native['providerSha256']
    build = Path(core['build']); inputs = {str(f.resolve()): sha(f) for f in [a.core_manifest,
             a.native_manifest, a.baseline / 'report.json', library, Path(__file__)]}

    def verify_core():
        for group in ['inputs', 'external', 'protected', 'tools', 'artifacts']:
            for f, h in core.get(group, {}).items(): assert sha(f) == h, f

    verify_core()
    objects = sorted((build / 'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
    ninja = (build / 'build.ninja').read_text()
    target = next(name for name in ('checked_mcu_group_test', 'checked_xtensa_gpio_test', 'checked_xtensa_dual_mcu_test') if 'build '+name+'.exe:' in ninja)
    section = ninja.split('build '+target+'.exe:')[1].split('\nbuild ')[0]
    expected = re.findall(r'CMakeFiles\\lasecsimul_test_common.dir\\[^ ]+\.obj', section.splitlines()[0])
    assert len(objects) == 80 and {str(f.relative_to(build)) for f in objects} == set(expected)
    archive = build / 'lqemu_checked_host.lib'
    inputs.update({str(f): sha(f) for f in [*objects, archive, build / 'build.ninja']})
    sources = {
        'checked_f411_hal_test': 'CheckedF411HalTest.cpp', 'checked_stm32_hal_test': 'CheckedStm32HalTest.cpp',
        'checked_f411_hal_io_test': 'CheckedF411HalIoTest.cpp', 'checked_stm32_hal_io_test': 'CheckedStm32HalIoTest.cpp',
        'checked_f411_hal_dma_test': 'CheckedF411HalDmaTest.cpp', 'checked_stm32_hal_dma_test': 'CheckedStm32HalDmaTest.cpp',
    }
    assert set(sources) == {Path(r['command'][0]).stem for r in baseline['cases']}
    env = vc_environment(); env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='0')
    cc = shutil.which('cl', path=env['PATH']); inputs[cc] = sha(cc); commands = []
    includes = [ROOT / f for f in ['core/src', 'core/include', 'engine/cpu/include', 'engine/core/include',
                                  'engine/chips/include', 'core/build/_deps/eigen-src', 'core/build/_deps/nlohmann_json-src/include']]
    libs = [lib for lib in section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split() if lib != 'lqemu_checked_host.lib']
    for target, name in sources.items():
        src = ROOT / 'core/test/core/mcu' / name; inputs[str(src)] = sha(src)
        cmd = [cc, '/nologo', '/std:c++20', '/EHsc', '/O2', '/MD', '/DNOMINMAX',
               *['/I' + str(f) for f in includes], str(src), '/Fo' + str(out) + '/', '/Fe' + str(out / (target + '.exe')),
               *map(str, objects), str(archive), *libs]
        commands.append(dict(name='build-' + target, command=cmd))
    save(out / 'commands.json', commands)

    def compile_one(row):
        with (out / (row['name'] + '.log')).open('wb') as log:
            r = subprocess.run(row['command'], env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, timeout=180)
        return r.returncode

    with ThreadPoolExecutor(max_workers=2) as pool:
        codes = list(pool.map(compile_one, commands))
    for row, code in zip(commands, codes):
        row.update(returncode=code, log=row['name']+'.log', logSha256=sha(out/(row['name']+'.log')))
    save(out / 'commands.json', commands); assert all(code == 0 for code in codes), codes
    artifacts = {str(out / (target + '.exe')): sha(out / (target + '.exe')) for target in sources}; rows = []
    for previous in baseline['cases']:
        name = previous['name']; cmd = previous['command'][:]; old_log = a.baseline / (name + '.log')
        inputs[str(old_log)] = sha(old_log)
        for f in cmd[2:4]: inputs[str(Path(f).resolve())] = sha(f)
        cmd[0] = str(out / Path(cmd[0]).name); cmd[1] = str(library); env['LASECSIMUL_LQEMU_CLOCK'] = previous['clock']
        with (out / (name + '.log')).open('wb') as log:
            r = subprocess.run(cmd, env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, timeout=60)
        row = dict(name=name, command=cmd, clock=previous['clock'], returncode=r.returncode,
            log=name+'.log', logSha256=sha(out/(name+'.log')))
        rows.append(row); save(out / 'runs.json', rows); assert r.returncode == 0, name
        old_trace = extract(old_log); assert old_trace and old_trace == extract(out / (name + '.log')), name
        row['baselineTraceEqual'] = True; save(out / 'runs.json', rows)
    verify_core()
    verify_native(native)
    for f, h in {**inputs, **artifacts}.items(): assert sha(f) == h, f
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands,
         cases=rows, baselineTracesEqual=True, coreObjectsReused=80, compiler='msvc', linkedCoreTarget=target,
         providerSha256=native['providerSha256'], nativeClosureVerified=True,
         scope='Current Core with accepted HAL cases and native provider; no accepted build was modified'))
    print(json.dumps(dict(passed=True, output=str(out), cases=len(rows))))


if __name__ == '__main__': main()
