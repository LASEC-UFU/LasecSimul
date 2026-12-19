"""Real CPU-AS listener fences and retirement with coordinated Core shutdown.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sha=lambda path:hashlib.sha256(path.read_bytes()).hexdigest()

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('exe','reference-exe','output-prefix'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    flags={'LASECSIMUL_QEMU_INPROC':'fiber','LASECSIMUL_LQEMU_TRACE':'1','LASECSIMUL_LQEMU_TRANSPORT_TRACE':'1'}
    for name in ['RCU_STOP','RCU_SELFTEST','TCG_RELEASE','CPU_TCG_RELEASE','CPU_TCG_SELFTEST',
        'TCG_CONTEXT_RELEASE','TCG_CONTEXT_SELFTEST','CPU_WORK_SELFTEST','IO_CLEANUP','DRAIN_THROUGH_IO',
        'DRAIN_THROUGH_IO_SELFTEST','TRANSPORT_RELEASE','TRANSPORT_RELEASE_SELFTEST','CPU_AS_RELEASE']:
        flags['LASECSIMUL_LQEMU_'+name]='1'
    for name in ['MEMORY','STORAGE','TLB','BITBAND']:flags['LASECSIMUL_LQEMU_'+name]='owned'
    flags['LASECSIMUL_LQEMU_CPU_AS_TRACE']='1'
    cases=[]
    for mode,disabled in [('released',None),('reference',None),('off','CPU_AS_RELEASE'),
        ('no-rcu','RCU_STOP'),('no-code','TCG_RELEASE'),('no-cpu','CPU_TCG_RELEASE'),
        ('no-protocol','DRAIN_THROUGH_IO'),('no-io','IO_CLEANUP')]:
        selected=dict(flags)
        if disabled:selected['LASECSIMUL_LQEMU_'+disabled]='0'
        exe=args.reference_exe if mode=='reference' else args.exe
        output=Path(str(args.output_prefix)+mode+'.json')
        if mode in ('released','reference','off'):
            fixture='engine/benchmarks/lib/stm32-stop-protocol.mjs'
            options=['--expect-probes','1']
        else:
            # This fixture can keep observing real coordinated stops when a
            # TCG/RCU prerequisite is absent. Its Windows objects stay retained.
            fixture='engine/benchmarks/lib/stm32-transport-release.mjs'
            selected['LASECSIMUL_LQEMU_TRANSPORT_RELEASE']='0'
            observation = ('CPU address-space retirement refused: RCU/TCG/CPU prerequisites required'
                if mode=='no-rcu' else 'CPU address spaces retained cpus=1 spaces=1 arrays=1 aliases=1')
            options=['--python',sys.executable,'--expect-released','0','--expect-log',observation]
        subprocess.run(['node',fixture,'--qemu-arm',str(exe.resolve()),'--rodadas','6',
            *options,'--saida',str(output)],env=dict(os.environ,**selected),check=True,timeout=180)
        report=json.loads(output.read_text())
        if not report['passed']:raise ValueError('CPU address-space lifecycle failed')
        cases.append({'mode':mode,'environment':selected,'report':str(output.resolve()),
            'reportSha256':sha(output),'fixture':fixture})
    Path(str(args.output_prefix)+'contracts.json').write_text(json.dumps({'passed':True,
        'fixtureSha256':sha(Path(__file__)),'cases':cases},indent=2)+'\n')
