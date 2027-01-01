"""Real Cortex-M3 provider through Core loader/Session, canonical SAM3X storage.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from test_service_api import ROOT, sha, save, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--provider-manifest', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--jobs', type=int, choices=(1, 2), default=2)
    args = parser.parse_args()
    manifest = args.provider_manifest.resolve()
    native = json.loads(manifest.read_text())
    assert native['passed'] and sha(native['provider']) == native['providerSha256']
    partial = native.get('nativeObjectReuse', False)
    def verify_provider():
        assert sha(native['provider']) == native['providerSha256']
        if 'sourceHashes' in native:
            verify_native(native)
        elif native.get('nativeReport'):
            parent=Path(native['nativeReport']).resolve()
            assert native.get('artifacts',{}).get(str(parent))==sha(parent)
            underlying=json.loads(parent.read_text())
            verify_native(underlying)
            assert underlying['provider']==native['provider'] and underlying['providerSha256']==native['providerSha256']
        else:
            epoch = manifest.parent/'epoch.json'
            assert sha(epoch) == native['epochSha256']
            for path, digest in json.loads(epoch.read_text())['inputs'].items():
                assert sha(path) == digest, path
            if partial:
                diagnostic = json.loads((manifest.parent/'diagnostic.json').read_text())
                for group in ('sourceDependencies', 'objectHashes'):
                    for path, digest in diagnostic[group].items():
                        assert sha(path) == digest, path
    verify_provider()
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    cpp = ['core/test/core/mcu/CheckedSam3xSessionTest.cpp', 'core/src/mcu/lqemu/CheckedCpuSession.cpp',
           'core/src/mcu/lqemu/CheckedCpuService.cpp', 'core/src/mcu/lqemu/CheckedFirmwareLoader.cpp']
    c = ['engine/chips/src/chip.c', 'engine/chips/src/chip_cpu.c', 'engine/core/src/memory.c', 'engine/core/src/chip_memory.c']
    includes = [ROOT/path for path in ('core/src', 'core/include', 'engine/cpu/include', 'engine/chips/include', 'engine/core/include')]
    inputs = {str(ROOT/name): sha(ROOT/name) for name in cpp+c+['engine/chips/sam3x8e-core.xml',
        'engine/tests/fixtures/sam3x_core.S', 'engine/tools/compile_chip.py']}
    inputs[str(Path(__file__).resolve())] = sha(__file__)
    for name in ('core/src/mcu/lqemu/CheckedCpuSession.hpp', 'core/src/mcu/lqemu/CheckedCpuService.hpp',
                 'core/src/mcu/CheckedFirmware.hpp', 'core/src/mcu/CheckedFirmwareLoader.hpp'):
        inputs[str(ROOT/name)] = sha(ROOT/name)
    for folder in ('engine/cpu/include/lqemu', 'engine/chips/include/lqemu', 'engine/core/include/lqemu'):
        for header in (ROOT/folder).glob('*.h'):
            inputs[str(header)] = sha(header)
    inputs[str(manifest)] = sha(manifest)
    inputs[str(Path(native['provider']))] = native['providerSha256']
    commands, rows, artifacts, generated = [], [], {}, {}
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    def run(name, command, current=env, timeout=180):
        command = list(map(str, command)); started = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log'); log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-started,
            log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert result.returncode == 0, (name, result.stdout[-3000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')
    cc = Path(shutil.which('arm-none-eabi-gcc', path=env['PATH']))
    objcopy = Path(shutil.which('arm-none-eabi-objcopy', path=env['PATH']))
    for tool in (cc, objcopy):
        inputs[str(tool)] = sha(tool)
    linker = out/'sam3x.ld'
    linker.write_text('ENTRY(reset)\nPHDRS { code PT_LOAD FLAGS(5); }\nSECTIONS { . = 0x80000; .text : { *(.text*) } :code }\n')
    generated[str(linker)] = sha(linker)
    elf = out/'sam3x.elf'; binary = out/'sam3x.bin'
    run('firmware', [cc, '-mcpu=cortex-m3', '-mthumb', '-nostdlib', '-Wl,--build-id=none', '-Wl,-T,'+str(linker),
        ROOT/'engine/tests/fixtures/sam3x_core.S', '-o', elf])
    run('raw', [objcopy, '-O', 'binary', elf, binary])
    artifacts[str(elf)] = sha(elf); artifacts[str(binary)] = sha(binary)
    descriptors = {}
    for hz in (4000000, 12000000, 84000000):
        tree = ET.parse(ROOT/'engine/chips/sam3x8e-core.xml')
        tree.getroot().find('cpu').set('reset-hz', str(hz))
        tree.getroot().find('clocks/clock').set('reset-hz', str(hz))
        xml = out/(str(hz)+'.xml'); tree.write(xml, encoding='utf-8')
        descriptor = out/(str(hz)+'.lqchip')
        run('descriptor-'+str(hz), [sys.executable, ROOT/'engine/tools/compile_chip.py', xml, '--output', descriptor, '--format', '3'])
        descriptors[hz] = descriptor
        generated[str(xml)] = sha(xml); artifacts[str(descriptor)] = sha(descriptor)
    project = out/'project'; project.mkdir()
    cmake = project/'CMakeLists.txt'
    cmake.write_text('\n'.join(['cmake_minimum_required(VERSION 3.20)', 'project(sam3x_session C CXX)',
        'set(CMAKE_C_STANDARD 11)', 'set(CMAKE_CXX_STANDARD 20)', 'if(MSVC)', 'add_compile_options(/EHsc)', 'endif()',
        'add_executable(session '+' '.join('"'+(ROOT/name).as_posix()+'"' for name in cpp+c)+')',
        'target_include_directories(session PRIVATE '+' '.join('"'+p.as_posix()+'"' for p in includes)+')',
        'if(MINGW)', 'target_link_options(session PRIVATE -municode)', 'endif()'])+'\n')
    generated[str(cmake)] = sha(cmake)
    for compiler in ('gcc', 'msvc'):
        current = dict(env) if compiler == 'gcc' else dict(vc_environment(), **{key: value for key, value in env.items() if key.startswith('LASECSIMUL_')})
        for key in list(current):
            if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
                current.pop(key)
        current['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
        current['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+current['PATH']
        build = out/('build-'+compiler)
        tool_c = shutil.which('gcc' if compiler == 'gcc' else 'cl', path=current['PATH'])
        tool_cpp = shutil.which('g++' if compiler == 'gcc' else 'cl', path=current['PATH'])
        for tool in (tool_c, tool_cpp):
            inputs[tool] = sha(tool)
        run('configure-'+compiler, ['cmake', '-S', project, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_COMPILER='+tool_c, '-DCMAKE_CXX_COMPILER='+tool_cpp], current)
        run('build-'+compiler, ['cmake', '--build', build, '--parallel', str(args.jobs)], current)
        exe = build/'session.exe'; artifacts[str(exe)] = sha(exe)
        for hz, descriptor in descriptors.items():
            for image in (elf, binary):
                for mode in ('exclusive', 'service'):
                    for owner in ('main', 'worker'):
                        name = f'{compiler}-{hz}-{image.suffix[1:]}-{mode}-{owner}'
                        text = run(name, [exe, native['provider'], descriptor, image, mode, owner], current, 60)
                        assert 'SAM3X CORE SESSION passed=1 profileRefusals=4 terminalClosed=1' in text
                        assert text.count('maps=retired') == (3 if mode == 'service' else 1)
                        assert 'quarantined' not in text and 'shutdown failed' not in text
                        rows.append(dict(name=name, compiler=compiler, hz=hz, image=image.suffix[1:], mode=mode, owner=owner,
                            epochs=3 if mode == 'service' else 1, passed=True, log=name+'.log', logSha256=sha(out/(name+'.log'))))
                        save(out/'runs.json', rows)
    verify_provider()
    for path, digest in {**inputs, **artifacts, **generated}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, generated=generated, commands=commands,
        rows=rows, provider=native['provider'], providerSha256=native['providerSha256'], partialProvider=partial,
        processes=len(rows), firmwareEpochs=sum(row['epochs'] for row in rows), coreModel='cortex-m3',
        cpuidPart='c23', fpu=False, irqLines=45, priorityBits=4, snapshotSupported=False,
        compilerJobs=args.jobs, fullSam3xAcceptance=False, arduinoDueAcceptance=False, nativeRuntimeRestart=False))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(rows))))


if __name__ == '__main__':
    main()
