"""Exercise each disabled prerequisite with actual Core/DLL reloads.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import os
from pathlib import Path
import subprocess

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, required=True)
    parser.add_argument('--output-prefix', type=Path, required=True)
    args = parser.parse_args()
    flags = {'LASECSIMUL_QEMU_INPROC': 'fiber', 'LASECSIMUL_LQEMU_TRACE': '1',
        'LASECSIMUL_LQEMU_RCU_STOP': '1', 'LASECSIMUL_LQEMU_TCG_RELEASE': '1',
        'LASECSIMUL_LQEMU_CPU_TCG_RELEASE': '1', 'LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE': '1',
        'LASECSIMUL_LQEMU_TCG_CONTEXT_SELFTEST': '1'}
    for name, disabled in [('off', 'TCG_CONTEXT_RELEASE'), ('no-rcu', 'RCU_STOP'),
                           ('no-code', 'TCG_RELEASE'), ('no-cpu', 'CPU_TCG_RELEASE')]:
        env = dict(os.environ, **flags)
        env['LASECSIMUL_LQEMU_'+disabled] = '0'
        subprocess.run(['node', 'engine/benchmarks/lib/stm32-fiber-exit.mjs',
            '--qemu-arm', str(args.exe.resolve()), '--rodadas', '2',
            '--expect-main-thread-join', '1', '--saida', str(args.output_prefix)+name+'.json'],
            env=env, check=True, timeout=120)
