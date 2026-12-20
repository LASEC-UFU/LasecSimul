"""Exercise the unwrapped experimental Core with the accepted real QEMU DLL.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'production-core', 'native-build', 'inventory',
                 'acceptance', 'controlled', 'output-prefix'):
        parser.add_argument('--'+name,type=Path,required=True)
    args = parser.parse_args()
    accepted = json.loads(args.acceptance.read_text())
    controlled = json.loads(args.controlled.read_text())
    original = dict(coreSha256=sha(args.production_core),
                    exeSha256=sha(args.native_build/'qemu-system-arm.exe'),
                    dllSha256=sha(args.native_build/'lqemu-arm.dll'))
    if (not accepted['passed'] or not controlled['passed'] or
            sha(args.inventory)!=accepted['inventorySha256'] or
            any(accepted[key]!=value or controlled['production'][key]!=value for key,value in original.items())):
        raise ValueError('accepted production or controlled regression differs')
    for name,digest in controlled['inputs'].items():
        if sha(ROOT/name)!=digest: raise ValueError('controlled source changed: '+name)
    executable_sha = sha(args.core)
    if executable_sha==original['coreSha256']: raise ValueError('experimental Core must be distinct')
    names = ['RCU_STOP','RCU_SELFTEST','TCG_RELEASE','CPU_TCG_RELEASE','CPU_TCG_SELFTEST',
             'TCG_CONTEXT_RELEASE','TCG_CONTEXT_SELFTEST','CPU_WORK_SELFTEST','IO_CLEANUP',
             'DRAIN_THROUGH_IO','DRAIN_THROUGH_IO_SELFTEST']
    runs=[]
    for mode in ['plain','drained','missing-cleanup']:
        env=dict(os.environ,LASECSIMUL_QEMU_INPROC='fiber',LASECSIMUL_LQEMU_TRACE='1',
                 LASECSIMUL_LQEMU_CLOCK='legacy' if mode=='plain' else 'rational')
        for name in names: env['LASECSIMUL_LQEMU_'+name]='0' if mode=='plain' else '1'
        if mode=='missing-cleanup': env['LASECSIMUL_LQEMU_IO_CLEANUP']='0'
        for name in ['MEMORY','STORAGE','TLB','BITBAND']: env['LASECSIMUL_LQEMU_'+name]='owned'
        output=Path(str(args.output_prefix)+'-'+mode+'.json')
        command=['node','engine/benchmarks/lib/stm32-fiber-exit.mjs','--core',str(args.core.resolve()),
                 '--qemu-arm',str((args.native_build/'qemu-system-arm.exe').resolve()),
                 '--rodadas','6','--expect-main-thread-join','1','--saida',str(output)]
        if mode!='plain': command+=['--expect-context-release','1','--expect-cpu-work-drain','1']
        if mode=='drained': command+=['--expect-io-cleanup','1','--expect-owner-cleanup','1']
        run=subprocess.run(command,cwd=ROOT,env=env,capture_output=True,text=True,timeout=180)
        if not output.is_file(): raise ValueError('runtime report missing: '+str(output)+'\n'+run.stdout+run.stderr)
        report=json.loads(output.read_text())
        joined=sum('main thread joined' in line for line in report['lifecycle'])
        returned=sum('lqemu_main voltou' in line for line in report['lifecycle'])
        parked=sum('CPU owner parked for I/O cleanup' in text for text in report['stoppedLogs'])
        ok=(run.returncode==0 and report['passed'] and report['rounds']==6 and
            report['coreSha256']==executable_sha and joined==8 and returned==8 and
            report['binary']['exeSha256']==original['exeSha256'] and
            report['binary']['dllSha256']==original['dllSha256'] and
            (parked==8 if mode=='drained' else parked==0))
        runs.append(dict(mode=mode,passed=ok,report=str(output),sha256=sha(output),
                         nativeMainThreadsJoined=joined,ownerCleanupParked=parked,
                         environment={k:v for k,v in env.items() if k.startswith('LASECSIMUL_')},
                         command=command,returncode=run.returncode,stdout=run.stdout,stderr=run.stderr))
        print(mode+': '+('passed' if ok else 'FAILED'),flush=True)
        if not ok: break
    passed=len(runs)==3 and all(run['passed'] for run in runs)
    if sha(args.core)!=executable_sha or any(sha(path)!=original[key] for key,path in [
            ('coreSha256',args.production_core),('exeSha256',args.native_build/'qemu-system-arm.exe'),
            ('dllSha256',args.native_build/'lqemu-arm.dll')]): raise ValueError('binaries changed during runtime test')
    report=dict(passed=passed,coreSha256=executable_sha,production=original,runs=runs,
                controlledSha256=sha(args.controlled),acceptanceSha256=sha(args.acceptance),
                inventorySha256=sha(args.inventory),driverSha256=sha(Path(__file__)),
                runtimeFixtureSha256=sha(ROOT/'engine/benchmarks/lib/stm32-fiber-exit.mjs'),
                scope='Unwrapped experimental full Core with accepted real DLL: reload, owner/RCU/I/O teardown and host callback compatibility. '
                      'Controlled regression separately forces the admitted-callback race; no forced race in real DLL, module unload, '
                      'new CPU API/Core queue installation, production promotion or whole-system speed acceptance.')
    Path(str(args.output_prefix)+'-campaign.json').write_text(json.dumps(report,indent=2)+'\n')
    raise SystemExit(0 if passed else 1)
