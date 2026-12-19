"""Negotiate with an older host/library and refuse a missing I/O prerequisite.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('exe', 'reference-exe', 'reference-core', 'output-prefix'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    flags = {'LASECSIMUL_QEMU_INPROC': 'fiber', 'LASECSIMUL_LQEMU_TRACE': '1'}
    for name in ['RCU_STOP','RCU_SELFTEST','TCG_RELEASE','CPU_TCG_RELEASE','CPU_TCG_SELFTEST',
                 'TCG_CONTEXT_RELEASE','TCG_CONTEXT_SELFTEST','CPU_WORK_SELFTEST','IO_CLEANUP',
                 'DRAIN_THROUGH_IO','DRAIN_THROUGH_IO_SELFTEST']:
        flags['LASECSIMUL_LQEMU_'+name] = '1'
    for name in ('MEMORY', 'STORAGE', 'TLB', 'BITBAND'): flags['LASECSIMUL_LQEMU_'+name] = 'owned'
    runs = []
    for mode in ('old-core', 'old-dll', 'missing-cleanup'):
        exe = args.reference_exe if mode == 'old-dll' else args.exe
        options = ['--expect-main-thread-join','1','--expect-context-release','1','--expect-cpu-work-drain','1']
        selected = dict(flags)
        if mode == 'old-core': options += ['--core', str(args.reference_core.resolve())]
        if mode == 'missing-cleanup': selected['LASECSIMUL_LQEMU_IO_CLEANUP'] = '0'
        else: options += ['--expect-io-cleanup','1']
        output = Path(str(args.output_prefix)+mode+'.json')
        subprocess.run(['node','engine/benchmarks/lib/stm32-fiber-exit.mjs','--qemu-arm',str(exe.resolve()),
            '--rodadas','6',*options,'--saida',str(output)],env=dict(os.environ, **selected),check=True,timeout=180)
        report = json.loads(output.read_text())
        if not report['passed'] or any('CPU owner parked' in log for log in report['stoppedLogs']):
            raise ValueError('unsupported stop protocol was entered')
        runs.append({'mode': mode, 'environment': selected, 'report': str(output.resolve()), 'reportSha256': sha(output)})
    Path(str(args.output_prefix)+'interop.json').write_text(json.dumps({'passed': True,
        'fixtureSha256': sha(Path(__file__)), 'runs': runs},indent=2)+'\n')
