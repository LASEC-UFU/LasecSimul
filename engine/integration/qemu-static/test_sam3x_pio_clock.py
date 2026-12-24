"""Nominal SAM3X PMC/PIO bootstrap in C11 and the real Core circuit.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import time
import uuid
from test_service_api import ROOT, sha, save, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'core', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--smoke', action='store_true')
    parser.add_argument('--warm-build', type=Path, help='Passed smoke directory, copied before any build; sources/artifacts verified')
    args = parser.parse_args()
    native = json.loads(args.native.read_text(encoding='utf-8'))
    baseline = json.loads(args.core.read_text(encoding='utf-8'))
    assert native['passed'] and native['sourceUnits'] == 916 and baseline['passed']
    verify_native(native)
    provider = Path(native['provider']); provider_hash = sha(provider)
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    source_build = Path(baseline['build']).resolve()
    protected = {str(p): sha(p) for p in source_build.rglob('*.obj')}
    for name in ('CMakeCache.txt', 'build.ninja', 'lqemu_checked_host.lib'):
        protected[str(source_build/name)] = sha(source_build/name)
    copy_build = source_build
    warm_delta = {}
    if args.warm_build:
        warm_report = args.warm_build.resolve()/'report.json'
        warm = json.loads(warm_report.read_text(encoding='utf-8'))
        assert warm['passed'] and warm['smoke']
        for group in ('inputs', 'protected', 'artifacts', 'generated'):
            for path, digest in warm[group].items():
                # The runner is not a linked input; it now adds the full matrix.
                resolved = Path(path).resolve()
                if resolved == Path(__file__).resolve():
                    continue
                if resolved in {ROOT/'core/test/core/mcu/CheckedSam3xPioClockTest.cpp',
                    ROOT/'engine/ip/src/sam_pmc.c', ROOT/'engine/tests/sam_pmc_test.c'} and sha(path) != digest:
                    warm_delta[path] = dict(previous=digest, current=sha(path))
                    continue
                assert sha(path) == digest, path
        copy_build = Path(warm['build'])
        for path in copy_build.rglob('*.obj'):
            protected[str(path)] = sha(path)
        for name in ('CMakeCache.txt', 'build.ninja', 'lqemu_checked_host.lib'):
            protected[str(copy_build/name)] = sha(copy_build/name)
        protected[str(warm_report)] = sha(warm_report)
    regression_rows = [row for row in baseline['commands'] if Path(row['command'][0]).is_relative_to(source_build)]
    assert len(regression_rows) == 448
    selected = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include',
        'core/test', 'core/CMakeLists.txt', 'engine/ip', 'engine/chips', 'engine/core',
        'engine/cpu/include', 'engine/CMakeLists.txt'], cwd=ROOT, text=True).splitlines()
    selected += ['core/src/mcu/lqemu/CheckedSam3xAdapter.cpp', 'core/src/mcu/lqemu/CheckedSam3xAdapter.hpp',
        'core/test/core/mcu/CheckedSam3xPioClockTest.cpp', 'engine/ip/src/sam_pio.c', 'engine/ip/src/sam_pmc.c',
        'engine/ip/include/lqemu/sam_pio.h', 'engine/ip/include/lqemu/sam_pmc.h',
        'engine/tests/sam_pio_test.c', 'engine/tests/sam_pmc_test.c', 'engine/tests/fixtures/sam3x_pio_clock.S',
        'engine/chips/sam3x8e-pio-clock.xml', 'engine/tools/compile_chip.py']
    inputs = {str(ROOT/name): sha(ROOT/name) for name in selected}
    for p in (args.native.resolve(), args.core.resolve(), Path(__file__).resolve(), provider):
        inputs[str(p)] = sha(p)
    artifacts, generated, commands, runs = {}, {}, [], []
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'

    def run(name, command, current=env, timeout=180, expected=0):
        command = list(map(str, command)); started = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log'); log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, expected=expected,
            seconds=time.monotonic()-started, log=log.name, logSha256=sha(log),
            environment={key: value for key, value in current.items() if key.startswith('LASECSIMUL_LQEMU_')}))
        save(out/'commands.json', commands)
        assert result.returncode == expected, (name, result.stdout[-4000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    for compiler in ('gcc', 'msvc'):
        current = dict(env) if compiler == 'gcc' else vc_environment()
        current['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+current['PATH']
        cc = shutil.which('gcc' if compiler == 'gcc' else 'cl', path=current['PATH'])
        cxx = shutil.which('g++' if compiler == 'gcc' else 'cl', path=current['PATH'])
        for tool in (cc, cxx):
            inputs[tool] = sha(tool)
        build = out/('portable-'+compiler)
        run(compiler+'-configure', ['cmake', '-S', ROOT/'engine', '-B', build, '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cxx], current)
        targets = ['sam_pio_test', 'sam_pmc_test', 'st_gpio_test', 'esp_gpio_test', 'avr_gpio_test', 'cpu_api_test']
        run(compiler+'-build', ['cmake', '--build', build, '--target', *targets, '--parallel', '2'], current)
        text = run(compiler+'-ctest', ['ctest', '--test-dir', build, '-R', '^('+'|'.join(targets)+')$', '-V', '--output-on-failure'], current)
        assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 6', text)
        assert 'SAM PIO drive=512 irq=1280 wp=13' in text
        assert 'SAM PMC startup=2 prescalers=16' in text
        for target in targets:
            exe = build/(target+'.exe'); artifacts[str(exe)] = sha(exe)
    armcc = Path(shutil.which('arm-none-eabi-gcc', path=env['PATH']))
    inputs[str(armcc)] = sha(armcc)
    linker = out/'sam3x.ld'
    linker.write_text('ENTRY(reset)\nPHDRS { code PT_LOAD FLAGS(5); }\nSECTIONS { . = 0x80000; .text : { *(.text*) } :code }\n', encoding='utf-8')
    generated[str(linker)] = sha(linker)
    elf = out/'sam3x-pio-clock.elf'
    run('firmware', [armcc, '-mcpu=cortex-m3', '-mthumb', '-nostdlib', '-Wl,--build-id=none',
        '-Wl,-T,'+str(linker), ROOT/'engine/tests/fixtures/sam3x_pio_clock.S', '-o', elf])
    artifacts[str(elf)] = sha(elf)
    descriptor = out/'sam3x8e-pio-clock.lqchip'
    run('descriptor', [sys.executable, ROOT/'engine/tools/compile_chip.py', ROOT/'engine/chips/sam3x8e-pio-clock.xml', '--format', '3', '--output', descriptor])
    artifacts[str(descriptor)] = sha(descriptor)
    build = out/'build'; shutil.copytree(copy_build, build, copy_function=shutil.copy2)
    (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
    (build/'CMakeCache.txt').write_bytes(b'')
    if warm_delta:
        # Force the explicitly recorded changed units in this private copy,
        # regardless of timestamps. Portable tests are always built fresh.
        for name in ('CMakeFiles/checked_sam3x_pio_clock_test.dir/test/core/mcu/CheckedSam3xPioClockTest.cpp.obj',
            'CMakeFiles/lqemu_checked_host.dir/C_/SourceCode/LasecSimul/engine/ip/src/sam_pmc.c.obj'):
            (build/name).unlink()
    before = {str(p.relative_to(build)): sha(p) for p in (build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj')}
    current = vc_environment(); current['PATH'] = env['PATH']+';'+current['PATH']
    for key in list(current):
        if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            current.pop(key)
    current['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    cc = shutil.which('cl', path=current['PATH'])
    targets = ['checked_sam3x_pio_clock_test']
    if not args.smoke:
        targets += sorted({Path(row['command'][0]).stem for row in regression_rows})
    run('core-configure', ['cmake', '-S', ROOT/'core', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(targets)], current)
    run('core-build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', '2'], current, 600)
    exe = build/'checked_sam3x_pio_clock_test.exe'; artifacts[str(exe)] = sha(exe)
    baseline_trace = {}
    factors = ('0',) if args.smoke else ('1', '1.5', '2', '2.5', '3', '0')
    origins = (0,) if args.smoke else (0, 123456789)
    modes = ('exclusive',) if args.smoke else ('exclusive', 'service')
    for factor in factors:
        for origin in origins:
            for mode in modes:
                for idle in (('1',) if args.smoke else ('0', '1')):
                    current['LASECSIMUL_LQEMU_IDLE_HORIZON'] = idle
                    name = f'core-{factor}-{origin}-{mode}-idle{idle}'
                    text = run(name, [exe, provider, descriptor, elf, factor, origin, mode], current, 60)
                    epochs = 3 if mode == 'service' else 1
                    assert f'SAM PIO CLOCK CORE epochs={epochs} PMC=5 IRQ12=electrical clocks=12,6,84MHz pins=103 maps=retired' in text
                    assert 'shutdown failed' not in text and 'quarantined' not in text
                    trace = '\n'.join(line for line in text.splitlines() if line.startswith('SAM TRACE '))
                    if mode not in baseline_trace:
                        baseline_trace[mode] = trace
                    assert baseline_trace[mode] == trace, ('virtual trace divergence', name)
                    runs.append(dict(name=name, factor=factor, origin=origin, mode=mode, idle=idle, epochs=epochs,
                        log=name+'.log', logSha256=sha(out/(name+'.log')), passed=True))
                    save(out/'runs.json', runs)
    current.pop('LASECSIMUL_LQEMU_IDLE_HORIZON', None)
    regressions = []
    if not args.smoke:
        def data_trace(text):
            return '\n'.join(line for line in text.splitlines() if line.startswith(('GPIO TRACE ', 'TRACE ',
                'XTENSA CIRCUIT ', 'XTENSA SERVICE CIRCUIT ', 'XTENSA DUAL CIRCUIT ', 'ioRam=', 'ioEdges=',
                'ioWrites=', 'ioReads=', 'ioIrqs=', 'ioClock=', 'ioInvalidations=', 'halRam=', 'halEdges=',
                'halWrites=', 'halControl=', 'halClock=')))
        for row in regression_rows:
            current['LASECSIMUL_LQEMU_IDLE_HORIZON'] = '0' if row['name'].endswith('idle0') else '1'
            for path in row['command'][1:]:
                candidate = Path(path)
                if candidate.is_file():
                    inputs[str(candidate.resolve())] = sha(candidate)
            command = [build/Path(row['command'][0]).relative_to(source_build), *row['command'][1:]]
            text = run('regression-'+row['name'], command, current, 60, row['returncode'])
            old_log = args.core.resolve().parent/row['log']
            assert sha(old_log) == row['logSha256']
            assert data_trace(text) == data_trace(old_log.read_text(encoding='utf-8', errors='replace')), row['name']
            regressions.append(dict(name=row['name'], expected=row['returncode'], traceEqual=True))
        for target in targets:
            exe = build/(target+'.exe'); artifacts[str(exe)] = sha(exe)
    verify_native(native)
    for path, digest in {**inputs, **protected, **artifacts, **generated}.items():
        assert sha(path) == digest, path
    unchanged = sum(sha(build/name) == digest for name, digest in before.items())
    save(out/'report.json', dict(passed=True, smoke=args.smoke, inputs=inputs, protected=protected, artifacts=artifacts,
        generated=generated, commands=commands, runs=runs, build=str(build), sourceBuild=str(source_build), copiedBuild=str(copy_build),
        provider=str(provider), providerSha256=provider_hash, processes=len(runs), epochs=sum(row['epochs'] for row in runs),
        commonObjects=len(before), unchangedCommonObjects=unchanged, nativeRebuild=False, regressions=regressions, warmSourceDelta=warm_delta,
        regressionProcesses=len(regressions), regressionTraceEqual=True,
        physicalSwitchTiming=False, fullSam3xAcceptance=False, arduinoDueAcceptance=False))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(runs))))


if __name__ == '__main__':
    main()
