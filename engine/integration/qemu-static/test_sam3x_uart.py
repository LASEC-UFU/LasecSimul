"""Recompose the real Core; run original Arduino Serial over an electrical wire.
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
import uuid
from test_service_api import ROOT, sha, save, vc_environment


def main():
    if not __debug__: raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('core-report', 'native-report', 'firmware-report', 'ip-report', 'output'):
        p.add_argument('--' + name, type=Path, required=True)
    p.add_argument('--smoke', action='store_true')
    p.add_argument('--build-base', type=Path, help='Copy an immutable earlier build phase; always reconfigure/build current sources')
    a = p.parse_args(); out = a.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    core, native, fw, ip = [json.loads(getattr(a, name).read_text(encoding='utf-8')) for name in
                            ('core_report', 'native_report', 'firmware_report', 'ip_report')]
    assert core['passed'] and native['passed'] and not native['nativeObjectReuse'] and native['sourceUnits'] == 916
    assert fw['compiled'] and fw['sdkSourcesUnmodified'] and fw['usbEnabled'] and len(fw['sources']) == 57 and ip['passed']
    protected = {}; artifacts = {}; commands = []; runs = []
    for name in ('core_report', 'native_report', 'firmware_report', 'ip_report'):
        path = getattr(a, name).resolve(); protected[str(path)] = sha(path)
    for report in (core, fw, ip):
        for group in ('artifacts', 'upstream', 'linkedInputs', 'generated'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, path; protected[path] = digest
    for report in (fw, ip):
        for path, digest in report['inputs'].items():
            assert sha(path) == digest, path; protected[path] = digest
    provider = Path(native['provider']); assert sha(provider) == native['providerSha256']
    protected[str(provider)] = sha(provider)
    selected = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include', 'core/test', 'core/CMakeLists.txt',
        'engine/ip', 'engine/periph', 'engine/core', 'engine/signal', 'engine/chips', 'engine/cpu/include', 'engine/CMakeLists.txt',
        'engine/tools/compile_chip.py'], cwd=ROOT, text=True).splitlines()
    selected += ['engine/ip/src/sam_uart.c', 'engine/ip/include/lqemu/sam_uart.h', 'engine/chips/sam3x8e-pio-clock-usb-adc-uart.xml',
        'engine/tests/fixtures/sam3x_arduino_uart_sketch.cpp', 'core/test/core/mcu/CheckedSam3xUartProfileTest.cpp',
        'core/test/core/mcu/CheckedSam3xArduinoUartTest.cpp', 'engine/integration/qemu-static/test_sam3x_uart.py',
        'engine/integration/qemu-static/test_service_api.py']
    inputs = {str(ROOT / name): sha(ROOT / name) for name in set(selected)}
    for name in selected:
        path = ROOT / name; target = out / 'source' / name; target.parent.mkdir(parents=True, exist_ok=True); target.write_bytes(path.read_bytes())
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_', 'LQEMU_TEST_')): env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;' + env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    msvc = vc_environment(); msvc['PATH'] = env['PATH'] + ';' + msvc['PATH']; cc = shutil.which('cl', path=msvc['PATH'])
    inputs[cc] = sha(cc)

    def run(name, command, current=None, timeout=600):
        command = list(map(str, command)); current = current or env; start = time.monotonic()
        result = subprocess.run(command, cwd=ROOT, env=current, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        path = out / (name + '.log'); path.write_bytes(result.stdout)
        commands.append(dict(name=name, command=command, returncode=result.returncode, seconds=time.monotonic()-start,
            environment={k:v for k,v in current.items() if k.startswith(('LASECSIMUL_LQEMU_', 'LQEMU_TEST_'))},
            log=path.name, logSha256=sha(path)))
        save(out / 'commands.json', commands)
        assert result.returncode == 0, (name, result.stdout[-12000:].decode(errors='replace'))
        return result.stdout.decode(errors='replace')

    targets = ['checked_sam3x_uart_profile_test', 'checked_sam3x_arduino_uart_test',
               'checked_sam3x_arduino_adc_corpus_test', 'checked_sam3x_adc_profile_test']
    source_delta = {}
    if a.build_base:
        phase = json.loads(a.build_base.read_text(encoding='utf-8'))
        protected[str(a.build_base.resolve())] = sha(a.build_base)
        for group in ('artifacts', 'protected'):
            for path, digest in phase[group].items():
                assert sha(path) == digest, path; protected[path] = digest
        allowed = {str(ROOT / name) for name in ('core/src/mcu/lqemu/CheckedSam3xAdapter.cpp',
            'core/test/core/mcu/CheckedSam3xUartProfileTest.cpp', 'core/test/core/mcu/CheckedSam3xArduinoUartTest.cpp',
            'engine/integration/qemu-static/test_sam3x_uart.py')}
        for path, digest in phase['inputs'].items():
            current = sha(path)
            if current != digest:
                assert path in allowed, path
                snapshot = a.build_base.parent / 'source' / Path(path).relative_to(ROOT)
                assert sha(snapshot) == digest, path; protected[str(snapshot)] = digest
                source_delta[path] = dict(before=digest, after=current, snapshot=str(snapshot))
        original = Path(phase['build'])
    else: original = Path(core['build'])
    build = out / 'build'
    for path in original.rglob('*.obj'): protected[str(path)] = sha(path)
    for name in ('CMakeCache.txt', 'build.ninja', 'lqemu_checked_host.lib'): protected[str(original / name)] = sha(original / name)
    shutil.copytree(original, build, copy_function=shutil.copy2)
    (build / 'CMakeCache.txt').rename(build / ('CMakeCache.reference-' + uuid.uuid4().hex + '.txt')); (build / 'CMakeCache.txt').write_bytes(b'')
    run('configure', ['cmake', '-S', ROOT / 'core', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER=' + cc, '-DCMAKE_CXX_COMPILER=' + cc,
        '-DFETCHCONTENT_SOURCE_DIR_EIGEN=' + str(ROOT / 'core/build/_deps/eigen-src'),
        '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=' + str(ROOT / 'core/build/_deps/nlohmann_json-src'),
        '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS=' + ';'.join(targets)], msvc)
    run('build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', '2'], msvc)
    for target in targets: artifacts[str(build / (target + '.exe'))] = sha(build / (target + '.exe'))
    artifacts[str(build / 'lqemu_checked_host.lib')] = sha(build / 'lqemu_checked_host.lib')
    descriptor = out / 'sam3x-uart.lqchip'; legacy = out / 'sam3x-adc.lqchip'
    for label, source, dest in (('uart', 'sam3x8e-pio-clock-usb-adc-uart', descriptor), ('adc', 'sam3x8e-pio-clock-usb-adc', legacy)):
        run('descriptor-' + label, [sys.executable, ROOT / 'engine/tools/compile_chip.py', ROOT / ('engine/chips/' + source + '.xml'), '--format', '3', '--output', dest])
        artifacts[str(dest)] = sha(dest)
    save(out / 'build-phase.json', dict(inputs=inputs, protected=protected, artifacts=artifacts, build=str(build), descriptor=str(descriptor), sourceDelta=source_delta))
    assert 'legacy=strict' in run('uart-profile', [build / 'checked_sam3x_uart_profile_test.exe', descriptor, legacy])
    assert 'IRQ37=level' in run('adc-profile', [build / 'checked_sam3x_adc_profile_test.exe', legacy])
    factors = ('0',) if a.smoke else ('1', '1.5', '2', '2.5', '3', '0')
    reference = {}
    for factor in factors:
        for origin in ((0,) if a.smoke else (0, 123456789)):
            for mode in (('service',) if a.smoke else ('exclusive', 'service')):
                for idle in (('1',) if a.smoke else ('0', '1')):
                    name = f'uart-{factor}-{origin}-{mode}-idle{idle}'; current = dict(env, LASECSIMUL_LQEMU_IDLE_HORIZON=idle)
                    command = [build / 'checked_sam3x_arduino_uart_test.exe', provider, descriptor, fw['elf'], factor, origin, mode,
                               hex(fw['symbols']['sam_arduino_state']), hex(fw['symbols']['sam_arduino_initialized'])]
                    text = run(name, command, current); epochs = 3 if mode == 'service' else 1
                    assert f'ARDUINO UART epochs={epochs} SDK=original USB=enabled parity=5 bytes=80 wireSamples=864 IRQ8=SDK-handler maps=retired negative=none' in text
                    trace = [line.split(' ', 3)[3] for line in text.splitlines() if line.startswith('UART TRACE 0 ')]
                    # Compare equal-origin MMIO, including timestamps, across pacing and idle policies.
                    key = origin
                    if key in reference: assert trace == reference[key], name
                    else: reference[key] = trace
                    runs.append(dict(name=name, kind='uart', factor=factor, origin=origin, mode=mode, idle=idle, epochs=epochs, passed=True))
    for mode in (('service',) if a.smoke else ('exclusive', 'service')):
        name = 'negative-unwired-' + mode
        text = run(name, [build / 'checked_sam3x_arduino_uart_test.exe', provider, descriptor, fw['elf'], '0', '0', mode,
                         hex(fw['symbols']['sam_arduino_state']), hex(fw['symbols']['sam_arduino_initialized']), 'unwired'],
                   dict(env, LASECSIMUL_LQEMU_IDLE_HORIZON='1'))
        assert 'negative=unwired-detected' in text
        runs.append(dict(name=name, kind='negative', epochs=3 if mode == 'service' else 1, passed=True))
    # Existing ADC corpus runs on the new bridge with byte-identical traces.
    previous = {c['name']:c for c in core['commands']}
    for case in core['runs']:
        if case['kind'] != 'arduino': continue
        if a.smoke and any(r['kind'] == 'regression' for r in runs): break
        old = previous[case['name']]; name = 'regression-' + case['name']
        current = dict(env); current.update(old['environment'])
        command = [build / 'checked_sam3x_arduino_adc_corpus_test.exe', *old['command'][1:]]
        text = run(name, command, current); old_log = a.core_report.parent / old['log']
        assert sha(old_log) == old['logSha256']; protected[str(old_log)] = sha(old_log)
        trace = lambda body: [s for s in body.splitlines() if s.startswith(('ARDUINO TRACE ', 'ARDUINO STATE '))]
        assert trace(text) == trace(old_log.read_text(encoding='utf-8')), name
        runs.append(dict(name=name, kind='regression', epochs=case['epochs'], passed=True))
    for group in (inputs, protected, artifacts):
        for path, digest in group.items(): assert sha(path) == digest, path
    save(out / 'report.json', dict(passed=True, smoke=a.smoke, inputs=inputs, protected=protected, artifacts=artifacts,
        commands=commands, runs=runs, build=str(build), descriptor=str(descriptor), provider=str(provider), firmware=fw['elf'], sourceDelta=source_delta,
        providerSha256=sha(provider), nativeProvider='immutable previously rebuilt 916-unit provider', nativeRebuiltHere=False, compilerJobs=2, testsSequential=True,
        fullPdcAccepted=False, fullDueBoardAccepted=False, physicalOracle=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, smoke=a.smoke, processes=len(runs)+2, epochs=sum(r['epochs'] for r in runs), output=str(out))))


if __name__ == '__main__': main()
