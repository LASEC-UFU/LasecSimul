"""Freeze and compile the owned DMA/RCC C models with GCC independently of Core.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import shutil
import subprocess
from pathlib import Path


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dist', type=Path, required=True)
    a = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    a.dist.mkdir(parents=True, exist_ok=False)
    names = ['engine/ip/include/lqemu/st_dma.h', 'engine/ip/src/st_dma.c', 'engine/tests/st_dma_test.c',
             'engine/ip/include/lqemu/st_rcc.h', 'engine/ip/src/st_rcc.c',
             'engine/ip/include/lqemu/st_rcc_clock.h', 'engine/ip/src/st_rcc_clock.c', 'engine/tests/st_rcc_clock_test.c', 'engine/tests/st_rcc_limits_test.c', 'engine/ip/include/lqemu/st_clock_control.h', 'engine/ip/src/st_clock_control.c', 'engine/tests/st_clock_control_test.c',
             'engine/periph/include/lqemu/tick_clock.h', 'engine/periph/src/tick_clock.c',
             'engine/tests/st_dma_peripheral_test.c', 'engine/tests/st_dma_burst_test.c', 'engine/tests/st_usart_test.c',
             'engine/ip/src/st_usart.c', 'engine/ip/include/lqemu/st_usart.h',
             'engine/signal/src/uart.c', 'engine/signal/include/lqemu/uart.h',
             'engine/core/src/time.c', 'engine/core/include/lqemu/time.h']
    bindings = {}
    for name in names:
        destination = a.dist / name
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / name, destination)
        bindings[name] = sha(destination)
    gcc = Path(shutil.which('gcc')).resolve()
    commands = []
    for optimization in ('-O0', '-O2'):
        for model, sources in (
            ('dma', ['engine/ip/src/st_dma.c', 'engine/periph/src/tick_clock.c', 'engine/tests/st_dma_test.c']),
            ('peripheral', ['engine/ip/src/st_dma.c', 'engine/periph/src/tick_clock.c', 'engine/tests/st_dma_peripheral_test.c']),
            ('burst', ['engine/ip/src/st_dma.c', 'engine/periph/src/tick_clock.c', 'engine/tests/st_dma_burst_test.c']),
            ('usart', ['engine/ip/src/st_usart.c', 'engine/periph/src/tick_clock.c', 'engine/signal/src/uart.c', 'engine/core/src/time.c', 'engine/tests/st_usart_test.c']),
            ('rcc', ['engine/ip/src/st_rcc.c', 'engine/ip/src/st_rcc_clock.c', 'engine/tests/st_rcc_clock_test.c']),
            ('rcc-limits', ['engine/ip/src/st_rcc.c', 'engine/ip/src/st_rcc_clock.c', 'engine/tests/st_rcc_limits_test.c']),
            ('clock-control', ['engine/ip/src/st_clock_control.c', 'engine/tests/st_clock_control_test.c'])):
            exe = (a.dist / (model + optimization + '.exe')).resolve()
            # All selected owned models are warning-clean under -Werror.
            build = [str(gcc), '-std=c11', optimization, '-Wall', '-Wextra', '-Werror',
                     '-I' + str((a.dist / 'engine/ip/include').resolve()), '-I' + str((a.dist / 'engine/periph/include').resolve()),
                     '-I' + str((a.dist / 'engine/signal/include').resolve()), '-I' + str((a.dist / 'engine/core/include').resolve()),
                     *(str((a.dist / s).resolve()) for s in sources), '-o', str(exe)]
            for cmd in (build, [str(exe)]):
                r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
                log = f'command-{len(commands)}.log'
                (a.dist / log).write_bytes(r.stdout)
                commands.append(dict(command=cmd, returncode=r.returncode, log=log, sha256=sha(a.dist / log)))
                print(model, optimization, 'build' if cmd == build else r.stdout.decode(errors='replace').strip(), r.returncode, flush=True)
                if r.returncode:
                    break
    for name, digest in bindings.items():
        assert sha(root / name) == sha(a.dist / name) == digest, name
    result = dict(passed=all(c['returncode'] == 0 for c in commands) and len(commands) == 28,
                  sourceBindings=bindings, commands=commands, compiler=dict(path=str(gcc), sha256=sha(gcc)))
    (a.dist / 'report.json').write_text(json.dumps(result, indent=2) + '\n')
    return 0 if result['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
