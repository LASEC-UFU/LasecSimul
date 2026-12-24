"""Cortex-M3 IRQ/SysTick in the real Core Scheduler across pacing and idle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
from test_service_scheduler import ROOT, SOURCES, INCLUDES, closure, sha, save, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'images', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--smoke', action='store_true')
    parser.add_argument('--reuse-binaries', type=Path, help='Verify and reuse an accepted smoke report; never rebuild it')
    args = parser.parse_args()
    native = json.loads(args.native.read_text()); images = json.loads(args.images.read_text())
    assert native['passed'] and images['passed'] and images['providerSha256'] == native['providerSha256']
    verify_native(native)
    for group in ('inputs', 'artifacts', 'generated'):
        for path, digest in images[group].items():
            assert sha(path) == digest, path
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    sources = [*[ROOT/name for name in SOURCES], ROOT/'core/src/simulation/Scheduler.cpp',
        ROOT/'core/src/mcu/lqemu/CheckedFirmwareLoader.cpp', ROOT/'engine/core/src/memory.c', ROOT/'engine/core/src/chip_memory.c',
        ROOT/'core/test/core/mcu/CheckedSam3xSchedulerTest.cpp']
    inputs = closure()
    for path in [*sources, Path(__file__).resolve(), args.native.resolve(), args.images.resolve()]:
        inputs[str(path)] = sha(path)
    inputs.update(images['artifacts']); generated, artifacts, commands, rows, baselines = {}, {}, [], [], {}
    if args.reuse_binaries:
        prior = json.loads(args.reuse_binaries.read_text())
        assert prior['passed'] and prior['providerSha256'] == native['providerSha256']
        for group in ('inputs', 'artifacts', 'generated'):
            for path, digest in prior[group].items():
                assert sha(path) == digest, path
        inputs[str(args.reuse_binaries.resolve())] = sha(args.reuse_binaries)
    project = out/'project'; project.mkdir(); cmake = project/'CMakeLists.txt'
    cmake.write_text('\n'.join(['cmake_minimum_required(VERSION 3.20)', 'project(sam3x_scheduler C CXX)',
        'set(CMAKE_C_STANDARD 11)', 'set(CMAKE_CXX_STANDARD 20)', 'if(MSVC)', 'add_compile_options(/EHsc)', 'endif()',
        'add_executable(scheduler '+' '.join('"'+p.as_posix()+'"' for p in sources)+')',
        'target_include_directories(scheduler PRIVATE '+' '.join('"'+p.as_posix()+'"' for p in INCLUDES)+')',
        'if(MINGW)', 'target_link_options(scheduler PRIVATE -municode)', 'endif()'])+'\n')
    generated[str(cmake)] = sha(cmake)
    def run(name, command, env):
        command = list(map(str, command)); started = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
        log = out/(name+'.log'); log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-started,
            log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert result.returncode == 0, (name, result.stdout[-3000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')
    for compiler in ('gcc', 'msvc'):
        env = dict(os.environ) if compiler == 'gcc' else vc_environment()
        for key in list(env):
            if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
                env.pop(key)
        env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
        env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
        build = (args.reuse_binaries.resolve().parent if args.reuse_binaries else out)/('build-'+compiler)
        cc = shutil.which('gcc' if compiler == 'gcc' else 'cl', path=env['PATH'])
        cxx = shutil.which('g++' if compiler == 'gcc' else 'cl', path=env['PATH'])
        for tool in (cc, cxx):
            inputs[tool] = sha(tool)
        if not args.reuse_binaries:
            run('configure-'+compiler, ['cmake', '-S', project, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cxx], env)
            run('build-'+compiler, ['cmake', '--build', build, '--parallel', '2'], env)
        exe = build/'scheduler.exe'; artifacts[str(exe)] = sha(exe)
        if args.reuse_binaries:
            assert prior['artifacts'][str(exe)] == sha(exe)
        for hz in ((4000000,) if args.smoke else (4000000, 12000000, 84000000)):
            for factor in (('0',) if args.smoke else ('1', '1.5', '2', '2.5', '3', '0')):
                for origin in ((0,) if args.smoke else (0, 123456789)):
                    for suffix in (('elf',) if args.smoke else ('elf', 'bin')):
                        for idle in ('0', '1'):
                            name = f'{compiler}-{hz}-{factor}-{origin}-{suffix}-{idle}'
                            text = run(name, [exe, native['provider'], args.images.parent/(str(hz)+'.lqchip'),
                                args.images.parent/('sam3x.'+suffix), factor, origin, idle, 'irq44'], env)
                            assert 'irq=44 systick=15 maps=retired trace=' in text
                            assert 'quarantined' not in text and 'shutdown failed' not in text
                            trace = text.split(' trace=')[-1].strip()
                            assert baselines.setdefault(hz, trace) == trace, name
                            rows.append(dict(name=name, compiler=compiler, hz=hz, factor=factor, origin=origin, image=suffix, idle=idle,
                                trace=trace, passed=True, log=name+'.log', logSha256=sha(out/(name+'.log'))))
                            save(out/'runs.json', rows)
    verify_native(native)
    for path, digest in {**inputs, **artifacts, **generated}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True, smoke=args.smoke, inputs=inputs, artifacts=artifacts, generated=generated,
        commands=commands, rows=rows, traces=baselines, processes=len(rows), providerSha256=native['providerSha256'],
        binariesReused=bool(args.reuse_binaries), sourcesAreSiliconCycles=False, gpioOrBoardAcceptance=False, arduinoDueAcceptance=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(rows), traces=baselines)))


if __name__ == '__main__':
    main()
