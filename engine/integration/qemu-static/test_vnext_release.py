"""Compare Windows transport objects across real Core/DLL shutdowns.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('exe','reference-exe','output-prefix'): parser.add_argument('--'+name,type=Path,required=True)
    args = parser.parse_args()
    flags={'LASECSIMUL_QEMU_INPROC':'fiber','LASECSIMUL_LQEMU_TRANSPORT_TRACE':'1'}
    for name in ['RCU_STOP','TCG_RELEASE','CPU_TCG_RELEASE','TCG_CONTEXT_RELEASE',
        'CPU_WORK_SELFTEST','IO_CLEANUP','DRAIN_THROUGH_IO','DRAIN_THROUGH_IO_SELFTEST',
        'TRANSPORT_RELEASE','TRANSPORT_RELEASE_SELFTEST']:
        flags['LASECSIMUL_LQEMU_'+name]='1'
    for name in ['MEMORY','STORAGE','TLB','BITBAND']:flags['LASECSIMUL_LQEMU_'+name]='owned'
    cases=[]
    for mode, disabled in [('released',None),('normal','TRANSPORT_RELEASE_SELFTEST'),
        ('reference',None),('off','TRANSPORT_RELEASE'),('no-rcu','RCU_STOP'),
        ('no-protocol','DRAIN_THROUGH_IO'),('no-io','IO_CLEANUP')]:
        env=dict(flags)
        if disabled:env['LASECSIMUL_LQEMU_'+disabled]='0'
        expected=mode in ('released','normal')
        exe=args.reference_exe if mode=='reference' else args.exe
        output=Path(str(args.output_prefix)+mode+'.json')
        subprocess.run(['node','engine/benchmarks/lib/stm32-transport-release.mjs',
            '--qemu-arm',str(exe.resolve()),'--python',sys.executable,
            '--rodadas','6','--expect-released','1' if expected else '0',
            '--expect-selftest','0' if mode=='normal' else '1','--saida',str(output)],
            env=dict(os.environ,**env),check=True,timeout=180)
        report=json.loads(output.read_text())
        if not report['passed']:raise ValueError('Windows transport object contract failed')
        cases.append({'mode':mode,'environment':env,'report':str(output.resolve()),'reportSha256':sha(output)})
    Path(str(args.output_prefix)+'objects.json').write_text(json.dumps({'passed':True,
        'fixtureSha256':sha(Path(__file__)),'cases':cases},indent=2)+'\n')
