"""Real Core cold-loader AVR/ARM campaign; does not execute a CPU provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

from test_service_api import ROOT, sha, save, vc_environment
from checked_firmware_fixtures import fixtures


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    names = ['core/src/mcu/lqemu/CheckedFirmwareLoader.cpp',
             'core/src/mcu/CheckedFirmwareLoader.hpp', 'core/src/mcu/CheckedFirmware.hpp',
             'core/test/core/mcu/CheckedFirmwareLoaderTest.cpp',
             'engine/tools/compile_chip.py', 'engine/tests/chip_compiler_test.py',
             'engine/tests/fixtures/avr_crt.c', 'engine/CMakeLists.txt']
    tracked = subprocess.check_output(['git', 'ls-files', 'engine'], cwd=ROOT, text=True).splitlines()
    names += [name for name in tracked if Path(name).suffix in ('.c', '.cpp', '.h', '.hpp', '.py', '.xml')]
    names += ['engine/chips/'+model+'-16mhz-cpu.xml' for model in ('atmega328p', 'atmega32u4')]
    names += ['engine/integration/qemu-static/' + name for name in
              ('test_avr_loader.py', 'checked_firmware_fixtures.py', 'test_service_api.py')]
    inputs = {str(ROOT / name): sha(ROOT / name) for name in names}
    save(out / 'inputs.json', inputs)
    env = dict(os.environ)
    prefix = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'
    env['PATH'] = prefix + env['PATH']
    tool_inputs = {}
    for tool in ('avr-gcc', 'avr-readelf', 'avr-objcopy', 'gcc', 'g++', 'cmake', 'ninja'):
        path = shutil.which(tool, path=env['PATH'])
        assert path, tool
        tool_inputs[path] = sha(path)
    commands = []
    artifacts = {}

    def run(name, cmd, environment=env):
        cmd = list(cmd)
        cmd[0] = shutil.which(cmd[0], path=environment['PATH']) or cmd[0]
        with (out / (name + '.log')).open('wb') as log:
            result = subprocess.run(cmd, cwd=ROOT, env=environment, stdout=log,
                                    stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=cmd, returncode=result.returncode))
        save(out / 'commands.json', commands)
        assert result.returncode == 0, name

    def descriptor(model, source=None):
        target = out / (model + '.lqchip')
        run('descriptor-' + model, [sys.executable, str(ROOT / 'engine/tools/compile_chip.py'),
            str(source or ROOT / ('engine/chips/' + model + '.xml')), '--format', '3', '--output', str(target)])
        artifacts[str(target)] = sha(target)
        return target

    arm = descriptor('stm32f405')
    arm_cases = fixtures(out / 'arm', arm)
    cases = []
    for model in ('atmega328p', 'atmega32u4'):
        desc = descriptor(model + '-16mhz-cpu')
        elf = out / (model + '.elf')
        binary = out / (model + '.bin')
        run(model + '-compile', ['avr-gcc', '-mmcu=' + model, '-Os',
            str(ROOT / 'engine/tests/fixtures/avr_crt.c'), '-o', str(elf)])
        run(model + '-headers', ['avr-readelf', '-h', '-l', str(elf)])
        run(model + '-binary', ['avr-objcopy', '-O', 'binary', str(elf), str(binary)])
        data = elf.read_bytes()
        ph = struct.unpack_from('<I', data, 28)[0]
        count = struct.unpack_from('<H', data, 44)[0]
        probes = []
        for i in range(count):
            typ, off, vma, lma, files, size, flags, align = struct.unpack_from('<8I', data, ph + 32*i)
            if typ != 1 or not size:
                continue
            if files:
                probes.append(dict(address=lma, bytes=list(data[off:off+files])))
            if vma >= 0x800100:
                probes.append(dict(address=vma, bytes=[0]*size))
        ram_size = 2560 if model == 'atmega32u4' else 2048
        probes.append(dict(address=0x800100+ram_size-1, bytes=[0]))

        def add(label, payload, valid=False, **fields):
            path = out / (model + '-' + label)
            path.write_bytes(payload)
            cases.append(dict(file=str(path), descriptor=str(desc), valid=valid,
                              model=model, probes=probes, **fields))

        add('real.elf', data, True)
        add('raw.bin', binary.read_bytes(), True)
        for label, at, value, fmt in (
            ('machine', 18, 40, 'H'), ('architecture', 36, 6, 'I'),
            ('entry', 24, 2, 'I'), ('dynamic', ph, 2, 'I'),
            ('odd-text', ph+16, 1, 'I'), ('relocated-text', ph+12, 2, 'I'),
            ('odd-vma', ph+8, 1, 'I'), ('non-executable-reset', ph+24, 4, 'I'),
            ('flash-overflow', ph+20, 32770, 'I'),
            ('sram-overflow', ph+32+20, ram_size+1, 'I')):
            changed = bytearray(data)
            struct.pack_into('<'+fmt, changed, at, value)
            add(label + '.elf', changed)
        add('odd.bin', b'\0\0\0')
        add('short.bin', b'\0')
        add('base.bin', binary.read_bytes(), base=2)
        add('memory-budget.bin', binary.read_bytes(), memoryLimit=1024)
        add('file-budget.elf', data, fileLimit=16)
        cases.append(dict(file=str(elf), descriptor=str(arm), valid=False))
        cases.append(dict(file=str(arm_cases['elf']), descriptor=str(desc), valid=False))
        # Well-formed descriptors with wrong chip geometry must be refused.
        xml = (ROOT / ('engine/chips/' + model + '-16mhz-cpu.xml')).read_text(encoding='utf-8')
        for label, before, after in [('ram', 'size="'+str(ram_size)+'"', 'size="4096"'),
                                     ('clock', 'reset-hz="16000000"', 'reset-hz="8000000"')]:
            path = out / (model+'-'+label+'.xml')
            path.write_text(xml.replace(before, after), encoding='utf-8')
            wrong = descriptor(model+'-'+label, path)
            cases.append(dict(file=str(elf), descriptor=str(wrong), valid=False))
        artifacts.update({str(p): sha(p) for p in (elf, binary)})
    manifest = out / 'avr-cases.json'
    save(manifest, dict(descriptor=str(arm), cases=cases))
    project = out / 'project'
    project.mkdir()
    cmake = '''cmake_minimum_required(VERSION 3.20)
project(loader_gate C CXX)
set(CMAKE_CXX_STANDARD 20)
enable_testing()
add_subdirectory("@ROOT@/engine" engine)
add_executable(loader "@ROOT@/core/src/mcu/lqemu/CheckedFirmwareLoader.cpp"
  "@ROOT@/core/test/core/mcu/CheckedFirmwareLoaderTest.cpp")
target_include_directories(loader PRIVATE "@ROOT@/core/src" "@ROOT@/core/build/_deps/nlohmann_json-src/include")
target_link_libraries(loader PRIVATE lqemu_chip_memory)
'''.replace('@ROOT@', ROOT.as_posix())
    (project / 'CMakeLists.txt').write_text(cmake, encoding='utf-8')
    for compiler in ('gcc', 'msvc'):
        host_env = vc_environment() if compiler == 'msvc' else dict(env)
        host_env['PATH'] = prefix + host_env['PATH']
        cc = shutil.which('cl', path=host_env['PATH']) if compiler == 'msvc' else shutil.which('gcc', path=host_env['PATH'])
        cxx = cc if compiler == 'msvc' else shutil.which('g++', path=host_env['PATH'])
        build = out / ('build-' + compiler)
        run(compiler+'-configure', ['cmake', '-S', str(project), '-B', str(build), '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cxx], host_env)
        run(compiler+'-build', ['cmake', '--build', str(build), '-j', '8'], host_env)
        run(compiler+'-portable', ['ctest', '--test-dir', str(build), '--output-on-failure'], host_env)
        exe = build / 'loader.exe'
        run(compiler+'-avr', [str(exe), str(manifest)], host_env)
        run(compiler+'-arm', [str(exe), str(arm_cases['manifest'])], host_env)
        artifacts[str(exe)] = sha(exe)
    for name, digest in {**inputs, **tool_inputs, **artifacts}.items():
        assert sha(name) == digest, name
    save(out / 'report.json', dict(passed=True, inputs=inputs, tools=tool_inputs, artifacts=artifacts,
         commands=commands, avrValid=sum(c['valid'] for c in cases),
         avrRefused=sum(not c['valid'] for c in cases),
         armValid=arm_cases['valid'], armRefused=arm_cases['refused'], runtimeSupport=False))
    print(json.dumps(dict(passed=True, output=str(out))))


if __name__ == '__main__':
    main()
