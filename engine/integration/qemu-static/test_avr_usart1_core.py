"""USART0/USART1 bank, electrical circuit and original Serial/Serial1 checks.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime, timezone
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
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('output', 'core-reference', 'engine-reference', 'sdk'):
        p.add_argument('--'+name, type=Path, required=True)
    p.add_argument('--build-base', type=Path)
    p.add_argument('--full-regression', action='store_true')
    a = p.parse_args()
    out = a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    commands, runs, inputs, protected, artifacts, builds = [], [], {}, {}, {}, {}

    def load(path):
        path = path.resolve()
        protected[str(path)] = sha(path)
        return json.loads(path.read_text(encoding='utf-8'))

    old, engine, sdk = map(load, (a.core_reference, a.engine_reference, a.sdk))
    assert old['passed'] and engine['passed'] and sdk['compiled']
    assert not sdk['sdkPatched'] and not sdk['frameworkStartupAccepted']
    names = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include', 'core/test', 'core/cmake', 'core/CMakeLists.txt',
        'engine/core', 'engine/cpu', 'engine/ip', 'engine/periph', 'engine/signal', 'engine/chips', 'engine/tests', 'engine/CMakeLists.txt',
        'project/schema/block-library'], cwd=ROOT, text=True).splitlines()
    names += [Path(__file__).relative_to(ROOT).as_posix(), 'engine/integration/qemu-static/test_avr_usart_controls.py',
        'engine/integration/qemu-static/test_service_api.py', 'engine/tools/compile_chip.py']
    for n in sorted(set(names)):
        f = ROOT/n
        inputs[str(f)] = sha(f)
        target = out/'source'/n
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(f, target)
    prefix = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'
    env = dict(os.environ)
    for k in list(env):
        if k.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
            env.pop(k)
    env['PATH'] = prefix+env['PATH']
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'

    def run(name, cmd, current=None, expected=0, timeout=180):
        current = current or env
        cmd = list(map(str, cmd))
        cmd[0] = shutil.which(cmd[0], path=current['PATH']) or cmd[0]
        log = out/(name+'.log')
        started, wall = datetime.now(timezone.utc).isoformat(), time.perf_counter()
        with log.open('wb') as stream:
            result = subprocess.run(cmd, cwd=ROOT, env=current, stdout=stream, stderr=subprocess.STDOUT, timeout=timeout)
        commands.append(dict(name=name, command=cmd, expected=expected, returncode=result.returncode,
            log=log.name, logSha256=sha(log), startedUtc=started, elapsedSeconds=time.perf_counter()-wall))
        save(out/'commands.json', commands)
        assert result.returncode == expected, (name, log.read_text(errors='replace')[-5000:])
        return log.read_text(encoding='utf-8', errors='replace')

    firmware, descriptors, providers, exes = {}, {}, {}, {}
    for model in ('atmega328p', 'atmega32u4'):
        descriptor = out/(model+'.lqchip')
        run('descriptor-'+model, ['C:/Program Files/Python312/python.exe', ROOT/'engine/tools/compile_chip.py',
            ROOT/('engine/chips/'+model+'-16mhz-cpu.xml'), '--format', 3, '--output', descriptor])
        descriptors[model] = descriptor
        elf = out/(model+'.elf')
        run('firmware-'+model, ['avr-gcc', '-mmcu='+model, '-nostdlib', '-Wl,-e,entry', '-Wl,-Ttext=0', ROOT/'engine/tests/fixtures/avr_usart_core.S', '-o', elf])
        run('listing-'+model, ['avr-objdump', '-d', elf])
        firmware[model] = elf
        for f in (elf, descriptor):
            artifacts[str(f)] = sha(f)
        for f in (sdk['firmwares'][model]['elf'],):
            assert sha(f) == sdk['artifacts'][f]
            protected[f] = sha(f)
    for compiler in ('gcc', 'msvc'):
        current = vc_environment() if compiler == 'msvc' else dict(env)
        current['PATH'] = prefix+current['PATH']
        cc = shutil.which('cl' if compiler == 'msvc' else 'gcc', path=current['PATH'])
        inputs[cc] = sha(cc)
        eb = out/(compiler+'-engine')
        run(compiler+'-engine-configure', ['cmake', '-S', ROOT/'engine', '-B', eb, '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER='+cc, '-DLQEMU_WITH_AVR_CHECKED_EXPERIMENT=ON'], current, timeout=300)
        run(compiler+'-engine-build', ['cmake', '--build', eb, '--parallel', 2], current, timeout=1800)
        body = run(compiler+'-engine-ctest', ['ctest', '--test-dir', eb, '--output-on-failure', '-j', 1], current, timeout=600)
        assert '100% tests passed' in body
        for target, expected_irq in (('avr_usart_test', '17/18/19'), ('avr_usart1_test', '24/25/26')):
            body = run(compiler+'-'+target, [eb/(target+'.exe')], current)
            assert 'txCases=23808 rxCases=23808' in body and 'IRQ='+expected_irq in body
        providers[compiler] = eb/'lqemu-cpu-avr.dll'
        reference = load(a.build_base)[compiler] if a.build_base else old['builds'][compiler]
        original = Path(reference['core'] if a.build_base else reference['path'])
        for f, h in reference['objects'].items():
            assert sha(f) == h, f
            protected[f] = h
        build = out/(compiler+'-core')
        shutil.copytree(original, build, copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
        (build/'CMakeCache.txt').write_bytes(b'')
        cmd = next(c['command'] for c in old['commands'] if c['name'] == compiler+'-configure').copy()
        cmd[cmd.index('-B')+1] = str(build)
        run(compiler+'-core-configure', cmd, current, timeout=300)
        run(compiler+'-core-build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', 2], current, timeout=1800)
        objects = {str(f): sha(f) for f in build.rglob('*.obj')}
        artifacts.update(objects)
        for f in (build/'compile_commands.json', build/('liblqemu_checked_host.a' if compiler == 'gcc' else 'lqemu_checked_host.lib')):
            artifacts[str(f)] = sha(f)
        builds[compiler] = dict(engine=str(eb), core=str(build), objects=objects,
            reusedObjects=sum(sha(build/Path(f).relative_to(original)) == h for f, h in reference['objects'].items()))
        for f in (*eb.glob('*.exe'), providers[compiler], *build.glob('*.exe')):
            artifacts[str(f)] = sha(f)
        exes[compiler] = build
        save(out/'builds.json', builds)
    run('usart-controls', [sys.executable, '-B', ROOT/'engine/integration/qemu-static/test_avr_usart_controls.py',
        '--output', out/'controls'], timeout=600)
    controls = load(out/'controls/report.json')
    assert controls['passed'] and controls['controls'] == 52
    # All builds finish before the sequential circuit campaign.
    def check(name, kind, cmd, epochs=2):
        body = run(name, cmd)
        if epochs:
            assert 'epochs=2' in body
        runs.append(dict(name=name, kind=kind, epochs=epochs, passed=True))
        save(out/'runs.json', runs)

    for compiler, build in exes.items():
        for model in ('atmega328p', 'atmega32u4'):
            for native, provider in providers.items():
                base = [provider, descriptors[model], firmware[model]]
                check(compiler+'-'+native+'-'+model+'-contract', 'contract', [build/'checked_avr_usart_contract_test.exe', *base])
                for rate in ('1', '1.5', '2', '2.5', '3', '0', 'switch'):
                    for origin in (0, 1000000000003):
                        label = compiler+'-'+native+'-'+model+'-'+rate+'-'+str(origin)
                        check(label+'-wire', 'wire', [build/'checked_avr_usart_test.exe', *base, rate, origin])
                        f = sdk['firmwares'][model]
                        check(label+'-serial', 'original-library', [build/'checked_avr_usart_arduino_test.exe', provider,
                            descriptors[model], f['elf'], rate, origin, f['symbols']['avr_uart_results'], f['symbols']['avr_uart_count']])
    prior = {c['name']: c for c in old['commands']}
    selected, skipped = set(), []
    for row in old['runs']:
        cmd = prior[row['name']]['command'].copy()
        compiler = next((c for c in exes if Path(cmd[0]).parent.resolve() == Path(old['builds'][c]['path']).resolve()), None)
        if compiler is None:
            continue  # Separate analysis/probe executables are not Core circuits.
        cmd[0] = exes[compiler]/Path(cmd[0]).name
        native = next(c for c in providers if Path(cmd[1]).resolve() == Path(engine['builds'][c]['path']).resolve()/'engine/lqemu-cpu-avr.dll')
        # The changed serial path has its complete crossed matrix above.
        # Other peripherals keep one circuit per kind/model/compiler, plus
        # every U4 ADC channel and single/free-running firmware. The optional
        # full replay retains all historical rate/origin/provider duplicates.
        key = (compiler, row['kind'], cmd[2], cmd[3] if row['kind'] == 'adc32u4' else '')
        if not a.full_regression and (native != compiler or key in selected):
            skipped.append(row['name'])
            continue
        selected.add(key)
        for f in cmd[2:4]:
            assert sha(f) == old['protected'].get(f, old['artifacts'].get(f)), f
            protected[f] = sha(f)
        cmd[1] = providers[native]
        check('regression-'+row['name'], 'regression-'+row['kind'], cmd, row.get('epochs', 0))
    assert all(sha(f) == h for f, h in inputs.items())
    assert all(sha(f) == h for f, h in protected.items())
    save(out/'report.json', dict(passed=True, inputs=inputs, protected=protected, artifacts=artifacts, commands=commands,
        runs=runs, builds=builds, epochs=sum(r['epochs'] for r in runs), compilerJobs=2, testsSequential=True,
        fullRegressionMatrix=a.full_regression, skippedHistoricalRegressions=skipped,
        negativeControls=controls['controls'], frameworkStartupAccepted=False, physicalTimingCertified=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, circuits=len(runs), epochs=sum(r['epochs'] for r in runs))))


if __name__ == '__main__':
    main()
