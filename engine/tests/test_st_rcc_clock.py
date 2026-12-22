#!/usr/bin/env python3
"""Freeze and validate the own RCC clock model; never builds/promotes QEMU/Core."""
import argparse
import hashlib
import importlib.util
import json
import random
import shutil
import subprocess
import struct
import sys
from pathlib import Path
from fractions import Fraction


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dist', type=Path, required=True)
    parser.add_argument('--timers', action='store_true')
    parser.add_argument('--pwm', action='store_true')
    parser.add_argument('--capture', action='store_true')
    parser.add_argument('--center', action='store_true')
    parser.add_argument('--slave', action='store_true')
    parser.add_argument('--etr', action='store_true')
    parser.add_argument('--linked', action='store_true')
    parser.add_argument('--usart', action='store_true')
    args = parser.parse_args()
    if args.usart:
        args.linked = True
    if args.linked:
        args.etr = True
    if args.etr:
        args.slave = True
    if args.slave:
        args.center = True
    if args.center:
        args.capture = True
    if args.capture:
        args.pwm = True
    if args.pwm:
        args.timers = True
    root = Path(__file__).resolve().parents[2]
    engine = root / 'engine'
    dist = args.dist.resolve()
    dist.mkdir(parents=True, exist_ok=False)
    paths = [engine / 'CMakeLists.txt']
    for directory in ('cpu', 'core', 'memory', 'ip', 'chips', 'tests', 'tools', 'signal', 'integration', 'periph'):
        paths.extend(p for p in (engine / directory).rglob('*')
                     if p.is_file() and p.suffix in ('.c', '.h', '.cpp', '.py', '.xml')
                     and 'results' not in p.parts and 'vendor' not in p.parts)
    paths = sorted(set(paths))
    manifest = []
    for p in paths:
        relative = p.relative_to(root).as_posix()
        target = dist / 'inputs' / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, target)
        manifest.append({'path': relative, 'sha256': sha(p)})
    (dist / 'inputs.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    report = {'kind': 'own-stm32-linked' if args.linked else 'own-stm32-etr' if args.etr else 'own-stm32-slave' if args.slave else 'own-stm32-center' if args.center else 'own-stm32-capture' if args.capture else 'own-stm32-pwm' if args.pwm else 'own-stm32-timer' if args.timers else 'own-stm32-rcc-clock', 'sourceBindings': manifest,
              'commands': [], 'passed': False,
              'limitations': ['model-only campaign; no Core MMIO/CPU clock transaction exercised here',
                              'nominal configurable readiness, no analog startup claim',
                              'no FLASH/VOS/CSS/RTC/PLLI2S/low-power model']}
    if args.usart:
        report['usart'] = True
        report['usartLimitations'] = ['asynchronous single-center RX model, no silicon majority/noise/CDC equivalence',
                                    'no IDLE/break/LIN/synchronous/flow-control/smartcard/IrDA/DMA',
                                    'no Core USART module, accepted GPIO routing or native CPU exercised here']
    oracle = None
    if args.timers:
        # Independent arithmetic: accumulate exact input-cycle fractions and
        # derive deadlines, including wide products and nonintegral Hz.
        rng = random.Random(402)
        now, rate, phase = 1234, Fraction(16000000), Fraction(0)
        lines = []
        for i in range(1000):
            target = now + rng.randrange(10**12)
            ticks = phase + (target-now)*rate/10**9
            whole = ticks.numerator//ticks.denominator
            phase = ticks-whole
            op = 'R' if i%3 else 'A'
            if op == 'R':
                rate = Fraction(rng.choice((16000000,168000000,84000000,8000000,125000000,8000001,39999999,391,15625)),rng.choice((1,2,4,8,16)))
            cycles = rng.randrange(1,2**20)
            when = target+(cycles-phase)*10**9/rate
            deadline = -(-when.numerator//when.denominator)
            lines.append(f'{op} {target} {rate.numerator} {rate.denominator} {whole} {phase.numerator} {phase.denominator} {cycles} {deadline}')
            now = target
        oracle = dist/'oracle.txt'
        oracle.write_bytes(('\n'.join(lines)+'\n').encode())
        report['oracle'] = {'path': str(oracle), 'sha256': sha(oracle), 'seed': 402, 'cases': len(lines)}
        report['timerLimitations'] = ['nominal TRGO/ITR/TRC event ordering; no MSM/DMA or silicon synchronization equivalence'] if args.linked else ['nominal ETR divider phase/filter/OCREF clear; no ITR/TRGO/DMA or silicon CDC equivalence'] if args.etr else ['nominal TI slave/encoder, sampled capture and center PWM; no ETR/ITR/TRGO/DMA or silicon CDC equivalence'] if args.slave else ['nominal center-aligned and sampled capture; no silicon CDC latency/slave/TRGO/DMA'] if args.center else ['nominal sampled input capture; no silicon CDC latency/center-aligned/slave/TRGO/DMA'] if args.capture else ['edge-aligned output/compare; no input capture/center-aligned/slave/TRGO/DMA'] if args.pwm else ['counter-model campaign; output/capture functions not exercised here']

    def command(argv, stdin=None):
        log = dist / f'command-{len(report["commands"]):02d}.log'
        with log.open('wb') as output:
            proc = subprocess.run([str(x) for x in argv], input=stdin.read_bytes() if stdin else None, stdout=output, stderr=subprocess.STDOUT)
        report['commands'].append({'argv': [str(x) for x in argv], 'returncode': proc.returncode,
                                   'log': log.name, 'sha256': sha(log)})
        if proc.returncode:
            raise RuntimeError(log.read_text(encoding='utf-8', errors='replace'))

    try:
        # Build the frozen copy, so a concurrent workspace edit cannot change inputs.
        source = dist / 'inputs' / 'engine'
        build = dist / 'build'
        command(['cmake', '-S', source, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release'])
        targets = ['st_gpio_test', 'st_exti_test', 'st_rcc_test', 'st_rcc_clock_test']
        if args.timers:
            targets += ['tick_clock_test', 'st_timer_test']
        for enabled, name in ((args.pwm,'pwm'), (args.capture,'capture'),
                              (args.center,'center'), (args.slave,'slave'), (args.etr,'etr'), (args.linked,'link')):
            if enabled:
                targets.append('st_timer_'+name+'_test')
        if args.usart:
            targets += ['st_usart_test', 'uart_signal_test']
        command(['cmake', '--build', build, '--parallel', '2', '--target', *targets])
        command(['ctest', '--test-dir', build, '--output-on-failure', '-R', '^('+'|'.join(targets)+')$'])
        command([build / 'st_rcc_clock_test.exe'])
        if oracle:
            command([build/'tick_clock_test.exe','oracle'],stdin=oracle)
            command([build/'st_timer_test.exe'])
            assert sha(oracle) == report['oracle']['sha256']
        if args.pwm:
            command([build/'st_timer_pwm_test.exe'])
        if args.capture:
            command([build/'st_timer_capture_test.exe'])
        if args.center:
            command([build/'st_timer_center_test.exe'])
        if args.slave:
            command([build/'st_timer_slave_test.exe'])
        if args.etr:
            command([build/'st_timer_etr_test.exe'])
        if args.linked:
            command([build/'st_timer_link_test.exe'])
        if args.usart:
            command([build/'st_usart_test.exe'])
        command([sys.executable, source / 'tools/compile_chip.py', source / 'chips/stm32f405-clock.xml',
                 '--format', '3', '--output', dist / 'clock-profile.lqchip', '--summary', dist / 'clock-profile.json'])
        spec = importlib.util.spec_from_file_location('frozen_chip_compiler', source / 'tools/compile_chip.py')
        compiler = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(compiler)
        image, rows = compiler.compile_descriptor(source / 'chips/stm32f405-clock.xml', 3)
        assert image == (dist / 'clock-profile.lqchip').read_bytes()
        strings = struct.unpack_from('<8s6I', image)[4]

        def string(offset):
            start = strings + offset
            return image[start:image.index(b'\0', start)].decode('utf-8')

        clocks = {string(row[0]): row[2] for row in rows['clock']}
        assert clocks['HSI'] == 16000000 and clocks['HSE'] == 8000000, clocks
        owner = next(i for i, row in enumerate(rows['peripheral']) if string(row[0]) == 'RCC')
        params = {string(row[1]): row[2] for row in rows['parameter'] if row[0] == owner}
        assert params == {'hsi-start-ns': 500, 'hse-start-ns': 1000, 'pll-lock-ns': 2000}, params
        assert [(row[1], string(row[2])) for row in rows['irq'] if row[0] == owner] == [(5, 'ready')]
        report['descriptorVerified'] = {'clocks': clocks, 'rccParameters': params, 'readyIrq': 5}
        artifacts = [build/'st_rcc_clock_test.exe',dist/'clock-profile.lqchip']
        if args.timers:
            artifacts.extend((build/'tick_clock_test.exe',build/'st_timer_test.exe',oracle))
        if args.pwm:
            artifacts.append(build/'st_timer_pwm_test.exe')
        if args.capture:
            artifacts.append(build/'st_timer_capture_test.exe')
        if args.center:
            artifacts.append(build/'st_timer_center_test.exe')
        if args.slave:
            artifacts.append(build/'st_timer_slave_test.exe')
        if args.etr:
            artifacts.append(build/'st_timer_etr_test.exe')
        if args.linked:
            artifacts.append(build/'st_timer_link_test.exe')
        if args.usart:
            artifacts.extend((build/'st_usart_test.exe',build/'uart_signal_test.exe'))
        report['artifacts'] = [{'path': str(p), 'sha256': sha(p)} for p in artifacts]
        report['passed'] = True
    except Exception as error:
        report['error'] = str(error)
    finally:
        report['workspaceStillMatches'] = all(sha(root / row['path']) == row['sha256'] for row in manifest)
        report['passed'] &= report['workspaceStillMatches']
        (dist / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'passed': report['passed'], 'report': str(dist / 'report.json'),
                      'commands': len(report['commands']), 'inputs': len(manifest)}))
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
