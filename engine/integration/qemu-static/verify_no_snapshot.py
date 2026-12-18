#!/usr/bin/env python3
"""Verify excluded snapshot persistence/jobs, real controls and firmware.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
from verify_registry import verify_differential
ROOT = Path(__file__).resolve().parents[3]
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()

def verify(args):
    marker = '.lqemu-mcu-profile.json' if args.profile else '.lqemu-no-snapshot.json'
    manifest=json.loads((args.source/marker).read_text())
    inventory=json.loads(args.inventory.read_text())
    if inventory['inputs_newer_than_object'] or inventory['extra_objects_without_depfiles']: raise ValueError('stale build evidence')
    if 'migration/channel-block.c' in inventory['sources'] or 'migration/channel-block.h' in inventory['includes']:
        raise ValueError('snapshot block channel still linked/included')
    for name,digest in manifest['sources'].items():
        if sha(ROOT/name)!=digest: raise ValueError('staging source changed')
    for name,digest in manifest['outputs'].items():
        if sha(args.source/name)!=digest: raise ValueError('installed source changed')
        section = 'includes' if name.startswith('include/') or name.endswith(('.h','.inc')) else 'sources'
        if not name.endswith('meson.build') and inventory[section][name]['sha256']!=digest: raise ValueError('compiled source changed')
    if inventory['sources']['migration/lqemu-no-snapshot.c']['spdx']!=['GPL-3.0-or-later']: raise ValueError('unexpected rejection source notice')
    source=(args.source/'migration/savevm.c').read_text()
    for removed in ('typedef struct SnapshotJob', 'snapshot_save_job_driver', 'snapshot_load_job_driver', 'snapshot_delete_job_driver', 'qemu_fopen_bdrv(', 'qmp_xen_save_devices_state(', 'qmp_snapshot_save('):
        if removed in source: raise ValueError('snapshot implementation remains: '+removed)
    diff=json.loads(args.differential.read_text());dll=verify_differential(diff,args.dll)
    if sha(args.exe.parent/'lqemu-arm.dll')!=dll: raise ValueError('adjacent DLL differs')
    controls=json.loads(args.controls.read_text())
    if not controls['passed'] or not controls['noMigration'] or not controls['noSnapshot'] or controls['exeSha256']!=sha(args.exe): raise ValueError('control coverage missing')
    if 'Snapshots are unavailable' not in controls.get('snapshotRejectedStderr',''): raise ValueError('CLI loadvm not rejected')
    if 'Migration is unavailable' not in controls.get('incomingRejectedStderr',''): raise ValueError('CLI migration not rejected')
    replies=controls['replies']; ids=controls['snapshotIds']
    if len(replies)!=24 or ids!=[19,20,21]: raise ValueError('snapshot/control case coverage changed')
    for index in ids:
        if 'Snapshots are unavailable' not in replies[index].get('error',{}).get('desc',''): raise ValueError('snapshot not rejected')
    if replies[22].get('return')!=[]: raise ValueError('rejected snapshots left jobs')
    for index in range(2,15):
        if 'Migration is unavailable' not in replies[index].get('error',{}).get('desc',''): raise ValueError('migration rejection regressed')
    if replies[15].get('return')!={}: raise ValueError('migration state changed')
    if any('return' not in replies[i] for i in (0,16,17,18,23)): raise ValueError('retained controls regressed')
    lifecycle=json.loads(args.lifecycle.read_text())
    if not lifecycle['passed'] or lifecycle['rounds']<6 or len(lifecycle['runs'])!=lifecycle['rounds'] or any(not c['passed'] for c in lifecycle['checks']): raise ValueError('reload coverage missing')
    if lifecycle['binary']['dllSha256']!=dll or lifecycle['coreSha256']!=sha(args.core): raise ValueError('reload artifacts differ')
    env={**os.environ,'LASECSIMUL_LQEMU_MEMORY':'owned','LASECSIMUL_LQEMU_STORAGE':'owned','LASECSIMUL_LQEMU_TLB':'owned','LASECSIMUL_LQEMU_BITBAND':'owned'}
    run=subprocess.run(['node','scripts/test-stm32-gdb.mjs','--qemu-arm',str(args.exe.resolve()),'--no-hmp','--owned-mmio','--owned-storage','--owned-bitband'],cwd=ROOT,env=env,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=120)
    output=run.stdout+run.stderr
    if run.returncode or any(s not in output for s in ('GDB without HMP terminal','issue 2697','issue 105','owned DBGMCU','owned storage','SRAM bitband')): raise ValueError('GDB regression: '+output)
    return {'passed':True,'scope':manifest['scope'],'dllSha256':dll,'exeSha256':sha(args.exe),'coreSha256':sha(args.core),
        'manifestSha256':sha(args.source/marker),'inventorySha256':sha(args.inventory),
        'controlsSha256':sha(args.controls),'lifecycleSha256':sha(args.lifecycle),'differentialSha256':sha(args.differential),
        'gdb':{'scriptSha256':sha(ROOT/'scripts/test-stm32-gdb.mjs'),'output':output}}

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('source','inventory','dll','exe','core','controls','lifecycle','differential','output'): parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--profile', action='store_true', help='verify final composed profile outputs instead of intermediate snapshot stage')
    args=parser.parse_args();result=verify(args)
    args.output.parent.mkdir(parents=True,exist_ok=True);args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('snapshot persistence exclusion verified')
