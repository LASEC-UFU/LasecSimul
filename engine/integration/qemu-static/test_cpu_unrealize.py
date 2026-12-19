"""Observe actual CPU/reset/VMState/GDB registration retirement and controls.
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
    flags={'LASECSIMUL_QEMU_INPROC':'fiber','LASECSIMUL_LQEMU_TRACE':'1',
        'LASECSIMUL_LQEMU_TRANSPORT_TRACE':'1','LASECSIMUL_LQEMU_CPU_UNREALIZE_TRACE':'1'}
    for name in ['RCU_STOP','RCU_SELFTEST','TCG_RELEASE','CPU_TCG_RELEASE','CPU_TCG_SELFTEST',
        'TCG_CONTEXT_RELEASE','TCG_CONTEXT_SELFTEST','CPU_WORK_SELFTEST','IO_CLEANUP','DRAIN_THROUGH_IO',
        'DRAIN_THROUGH_IO_SELFTEST','TRANSPORT_RELEASE','TRANSPORT_RELEASE_SELFTEST','CPU_AS_RELEASE','CPU_UNREALIZE']:
        flags['LASECSIMUL_LQEMU_'+name]='1'
    for name in ['MEMORY','STORAGE','TLB','BITBAND']:flags['LASECSIMUL_LQEMU_'+name]='owned'
    cases=[]
    for mode,disabled in [('released',None),('reference',None),('off','CPU_UNREALIZE'),
        ('no-as','CPU_AS_RELEASE'),('no-rcu','RCU_STOP'),('no-code','TCG_RELEASE'),
        ('no-cpu','CPU_TCG_RELEASE'),('no-protocol','DRAIN_THROUGH_IO'),('no-io','IO_CLEANUP')]:
        selected=dict(flags)
        if disabled:selected['LASECSIMUL_LQEMU_'+disabled]='0'
        exe=args.reference_exe if mode=='reference' else args.exe
        output=Path(str(args.output_prefix)+mode+'.json')
        if mode in ('released','reference','off','no-as'):
            fixture='engine/benchmarks/lib/stm32-stop-protocol.mjs'; options=['--expect-probes','1']
        else:
            fixture='engine/benchmarks/lib/stm32-transport-release.mjs'
            selected['LASECSIMUL_LQEMU_TRANSPORT_RELEASE']='0'
            options=['--python',sys.executable,'--expect-released','0','--expect-log',
                'CPU registrations retained cpus=1 realized=1 reset=1 vmstate=2 gdbArrays=1']
        subprocess.run(['node',fixture,'--qemu-arm',str(exe.resolve()),'--rodadas','6',
            *options,'--saida',str(output)],env=dict(os.environ,**selected),check=True,timeout=180)
        report=json.loads(output.read_text())
        if not report['passed']:raise ValueError('CPU registration lifecycle failed')
        logs=report.get('stoppedLogs') or [item['logs'] for item in report['instances']]
        for log in logs:
            retired='CPU registrations retired cpus=1 reset=1 vmstate=2 gdbArrays=1 listed=0; RCU completion required'
            completed='CPU registrations quiescent cpus=1 listed=0 reset=0 vmstate=0 gdbArrays=0; parent objects retained'
            if mode=='released':
                markers=['CPU TCG resources retired',retired,'RCU callbacks drained and thread joined; pending=0',completed]
                positions=[log.find(marker) for marker in markers]
                if any(log.count(marker)!=1 for marker in markers) or positions!=sorted(positions):
                    raise ValueError('CPU registration retirement/RCU order differs')
            else:
                if 'CPU registrations retired' in log or 'CPU registrations quiescent' in log:
                    raise ValueError('CPU registrations removed without prerequisites')
                if mode!='reference' and 'CPU registrations retained cpus=1 realized=1 reset=1 vmstate=2 gdbArrays=1' not in log:
                    raise ValueError('CPU registration control did not observe retained registrations')
        cases.append({'mode':mode,'environment':selected,'report':str(output.resolve()),
            'reportSha256':sha(output),'fixture':fixture})
    Path(str(args.output_prefix)+'contracts.json').write_text(json.dumps({'passed':True,
        'fixtureSha256':sha(Path(__file__)),'cases':cases},indent=2)+'\n')
