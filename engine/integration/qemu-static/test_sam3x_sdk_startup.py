"""Unmodified pinned SAM/CMSIS Reset_Handler, SystemInit and linker in Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import time
import uuid
from test_service_api import ROOT, NATIVE, sha, save, vc_environment
from test_context_retirement import verify as verify_native

SDK_COMMIT = '790ff2c852bf159787a9966bddee4d9f55352d15'
FAMILY = 'system/CMSIS/Device/ATMEL/sam3xa'
SDK_PATHS = ['system/CMSIS/CMSIS/Include', FAMILY+'/include',
    FAMILY+'/source/system_sam3xa.c', FAMILY+'/source/gcc/startup_sam3xa.c',
    'variants/arduino_due_x/linker_scripts/gcc/flash.ld']


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'core', 'sdk', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--smoke', action='store_true')
    parser.add_argument('--reuse-binaries', type=Path, help='Passed smoke report, verified without rebuilding its accepted directory')
    args = parser.parse_args()
    native = json.loads(args.native.read_text(encoding='utf-8'))
    base = json.loads(args.core.read_text(encoding='utf-8'))
    assert native['passed'] and native['sourceUnits'] == 916 and base['passed']
    verify_native(native)
    provider = Path(native['provider']); assert sha(provider) == native['providerSha256']
    assert subprocess.check_output(['git', '-C', str(args.sdk), 'rev-parse', 'HEAD'], text=True).strip() == SDK_COMMIT
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    selected = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include', 'core/test', 'core/CMakeLists.txt',
        'engine/ip', 'engine/chips', 'engine/core', 'engine/cpu/include'], cwd=ROOT, text=True).splitlines()
    selected += ['core/test/core/mcu/CheckedSam3xSdkStartupTest.cpp', 'engine/tests/fixtures/sam3x_sdk_startup.c',
        'engine/tests/fixtures/sam3x_sdk_state.h', 'engine/tools/compile_chip.py']
    inputs = {str(ROOT/name): sha(ROOT/name) for name in selected}
    for path in (args.native.resolve(), args.core.resolve(), Path(__file__).resolve(), provider):
        inputs[str(path)] = sha(path)
    # Current owned native inputs must match the accepted provider's packet.
    packet = args.native.resolve().parent.parent/'packet'
    for name in NATIVE:
        assert sha(ROOT/name) == sha(packet/'fs/project'/name), name
        inputs[str(ROOT/name)] = sha(ROOT/name)
    commands, runs, artifacts, generated, upstream, protected = [], [], {}, {}, {}, {}
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_TEST_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'

    def run(name, command, current=env, timeout=180):
        command = list(map(str, command)); started = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, timeout=timeout)
        log = out/(name+'.log'); log.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode,
            seconds=time.monotonic()-started, log=log.name, logSha256=sha(log),
            environment={k: v for k, v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}))
        save(out/'commands.json', commands)
        assert not result.returncode, (name, result.stdout[-5000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    if args.reuse_binaries:
        reference_path = args.reuse_binaries.resolve()
        reference = json.loads(reference_path.read_text(encoding='utf-8'))
        assert reference['passed'] and reference['smoke'] and reference['sdkCommit'] == SDK_COMMIT
        assert reference['providerSha256'] == native['providerSha256']
        for group in ('inputs', 'protected', 'artifacts', 'generated', 'upstream'):
            for path, digest in reference[group].items():
                assert sha(path) == digest, path
                protected[path] = digest
        protected[str(reference_path)] = sha(reference_path)
        exe, elf, descriptor = map(Path, (reference['exe'], reference['elf'], reference['descriptor']))
        symbols = reference['symbols']; build = Path(reference['build']); upstream = reference['upstream']
    else:
        # Export Git blobs instead of filtered checkout bytes. No SDK source is
        # edited, generated from register lists, or replaced with a test stub.
        sdk = out/'sdk'; sdk.mkdir()
        raw = subprocess.check_output(['git', '-C', str(args.sdk), 'archive', SDK_COMMIT, *SDK_PATHS])
        with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
            for member in archive.getmembers():
                target = (sdk/member.name).resolve()
                assert target.is_relative_to(sdk) and (member.isfile() or member.isdir())
                if member.isdir():
                    target.mkdir(parents=True, exist_ok=True)
                else:
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.extractfile(member).read())
                    upstream[str(target)] = sha(target)
        startup = sdk/FAMILY/'source/gcc/startup_sam3xa.c'
        system = sdk/FAMILY/'source/system_sam3xa.c'
        linker = sdk/'variants/arduino_due_x/linker_scripts/gcc/flash.ld'
        handlers = sorted(set(re.findall(r'\(void\*\)\s*(\w+_Handler)', startup.read_text(encoding='utf-8')))-
            {'Reset_Handler', 'SysTick_Handler', 'PIOB_Handler'})
        assert len(handlers) > 40
        defaults = out/'sam3x_test_handlers.h'
        defaults.write_text('/* Generated fault policy for unused upstream vectors; GPL-3.0-or-later. */\n'+
            '\n'.join(f'void {name}(void) __attribute__((weak,alias("Fault_Handler")));' for name in handlers)+'\n', encoding='utf-8')
        generated[str(defaults)] = sha(defaults)
        tools = {name: Path(shutil.which('arm-none-eabi-'+name, path=env['PATH'])) for name in ('gcc', 'nm', 'readelf', 'objdump')}
        inputs.update({str(path): sha(path) for path in tools.values()})
        includes = [sdk/FAMILY/'include', sdk/'system/CMSIS/CMSIS/Include', ROOT/'engine/tests/fixtures', out]
        sources = [startup, system, ROOT/'engine/tests/fixtures/sam3x_sdk_startup.c']; objects = []
        for index, source in enumerate(sources):
            obj = out/f'firmware-{index}.o'; dep = out/f'firmware-{index}.d'
            run(f'compile-firmware-{index}', [tools['gcc'], '-mcpu=cortex-m3', '-mthumb', '-std=gnu11', '-Os', '-g0',
                '-ffreestanding', '-fno-builtin', '-fno-tree-loop-distribute-patterns', '-ffunction-sections', '-fdata-sections',
                '-D__SAM3X8E__', *['-I'+str(p) for p in includes], '-MD', '-MF', dep, '-c', source, '-o', obj])
            objects.append(obj); artifacts[str(obj)] = sha(obj); generated[str(dep)] = sha(dep)
            body = re.split(r':\s', dep.read_text(encoding='utf-8'), maxsplit=1)[1].replace('\\\n', ' ')
            for token in re.findall(r'(?:\\.|[^\s])+', body):
                path = Path(token.replace('\\ ', ' ').replace('\\:', ':')).resolve()
                assert path.is_file(), path
                if path.is_relative_to(sdk):
                    assert str(path) in upstream
                else:
                    inputs[str(path)] = sha(path)
        elf = out/'sam3x-sdk.elf'
        run('link-firmware', [tools['gcc'], '-mcpu=cortex-m3', '-mthumb', '-nostdlib', '-Wl,--gc-sections',
            '-Wl,--build-id=none', '-Wl,-e,Reset_Handler', '-Wl,-T,'+str(linker), *objects, '-o', elf])
        artifacts[str(elf)] = sha(elf)
        text = run('firmware-symbols', [tools['nm'], '-n', elf])
        run('firmware-segments', [tools['readelf'], '-lW', elf])
        run('firmware-disassembly', [tools['objdump'], '-d', elf])
        labels = {name: int(address, 16) for address, name in re.findall(r'^([0-9a-fA-F]+)\s+\w\s+(\w+)\s*$', text, re.M)}
        symbols = {name: labels[name] for name in ('main', 'Reset_Handler', 'SystemInit', 'SystemCoreClockUpdate',
            'system_init_flash', 'SystemCoreClock', 'exception_table', 'sam_state', 'sam_initialized', 'sam_zero', '_estack')}
        assert symbols['exception_table'] == 0x80000 and symbols['_estack'] == 0x20088000
        assert 0x20070000 <= symbols['sam_state'] < 0x20080000
        save(out/'symbols.json', symbols); generated[str(out/'symbols.json')] = sha(out/'symbols.json')
        descriptor = out/'sam3x8e-pio-clock.lqchip'
        run('descriptor', [sys.executable, ROOT/'engine/tools/compile_chip.py', ROOT/'engine/chips/sam3x8e-pio-clock.xml', '--format', '3', '--output', descriptor])
        artifacts[str(descriptor)] = sha(descriptor)
        original = Path(base['build']).resolve()
        for path in original.rglob('*.obj'):
            protected[str(path)] = sha(path)
        for name in ('CMakeCache.txt', 'build.ninja', 'lqemu_checked_host.lib'):
            protected[str(original/name)] = sha(original/name)
        build = out/'build'; shutil.copytree(original, build, copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
        (build/'CMakeCache.txt').write_bytes(b'')
        current = vc_environment(); current['PATH'] = env['PATH']+';'+current['PATH']
        cc = shutil.which('cl', path=current['PATH']); inputs[cc] = sha(cc)
        run('core-configure', ['cmake', '-S', ROOT/'core', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_COMPILER='+cc, '-DCMAKE_CXX_COMPILER='+cc,
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(ROOT/'core/build/_deps/eigen-src'),
            '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(ROOT/'core/build/_deps/nlohmann_json-src'),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS=checked_sam3x_sdk_startup_test'], current)
        run('core-build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', '2'], current, 600)
        exe = build/'checked_sam3x_sdk_startup_test.exe'; artifacts[str(exe)] = sha(exe)
    trace_reference = {}
    factors = ('0',) if args.smoke else ('1', '1.5', '2', '2.5', '3', '0')
    origins = (0,) if args.smoke else (0, 123456789)
    modes = ('exclusive',) if args.smoke else ('exclusive', 'service')
    grid = [(factor, origin, mode, idle, 'normal') for factor in factors for origin in origins for mode in modes
        for idle in (('1',) if args.smoke else ('0', '1'))]
    if not args.smoke:
        grid += [('0', 0, mode, idle, 'skip-reset') for mode in ('exclusive', 'service') for idle in ('0', '1')]
    for factor, origin, mode, idle, control in grid:
        env['LASECSIMUL_LQEMU_IDLE_HORIZON'] = idle
        name = f'core-{factor}-{origin}-{mode}-idle{idle}-{control}'
        text = run(name, [exe, provider, descriptor, elf, factor, origin, mode, hex(symbols['sam_state']), hex(symbols['main']), control], timeout=240)
        epochs = 3 if mode == 'service' else 1
        assert f'SAM SDK CORE epochs={epochs} reset=' in text and 'RAM=poisoned maps=retired' in text
        assert 'shutdown failed' not in text and 'quarantined' not in text
        trace = '\n'.join(line for line in text.splitlines() if line.startswith(('SDK TRACE ', 'SDK STATE ')))
        key = (mode, control)
        if key not in trace_reference:
            trace_reference[key] = trace
        assert trace_reference[key] == trace, ('virtual trace divergence', name)
        runs.append(dict(name=name, factor=factor, origin=origin, mode=mode, idle=idle, control=control,
            epochs=epochs, log=name+'.log', logSha256=sha(out/(name+'.log')), passed=True))
        save(out/'runs.json', runs)
    verify_native(native)
    for path, digest in {**inputs, **protected, **artifacts, **generated, **upstream}.items():
        assert sha(path) == digest, path
    save(out/'report.json', dict(passed=True, smoke=args.smoke, binariesReused=bool(args.reuse_binaries),
        inputs=inputs, protected=protected, artifacts=artifacts, generated=generated, upstream=upstream,
        commands=commands, runs=runs, sdkCommit=SDK_COMMIT, symbols=symbols, build=str(build),
        exe=str(exe), elf=str(elf), descriptor=str(descriptor), provider=str(provider), providerSha256=native['providerSha256'],
        processes=len(runs), epochs=sum(row['epochs'] for row in runs), upstreamResetUnmodified=True,
        upstreamSystemUnmodified=True, upstreamLinkerUnmodified=True, fullArduinoAcceptance=False,
        sdkSystemLicenseMarker='$asf_license$; component distribution review remains open'))
    print(json.dumps(dict(passed=True, output=str(out), processes=len(runs))))


if __name__ == '__main__':
    main()
