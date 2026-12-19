"""Check registration-retirement reports against actual compiled producers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from stage_mcu_profile import ROOT, sha
from verify_cpu_work import assertion_configuration


def verify(source, inventory_path, exe, core, reference, acceptance, contracts):
    inventory=json.loads(inventory_path.read_text())
    accepted=json.loads(acceptance.read_text())
    raw=(reference/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw)!=accepted['inventorySha256']:
        raise ValueError('CPU unrealize frozen inventory differs')
    old=json.loads(raw)
    identity={'exeSha256':sha(exe.read_bytes()),'dllSha256':sha(exe.with_name('lqemu-arm.dll').read_bytes())}
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((reference/name).read_bytes())!=accepted[key]:raise ValueError('CPU unrealize frozen producer differs')
    for name in ('cpu-target.c','hw/arm/armv7m.c','hw/core/reset.c','migration/savevm.c','accel/tcg/tb-maint.c','system/lqemu-dll.c'):
        before=(reference/name).read_bytes(); current=(source/name).read_bytes()
        if sha(before)!=old['sources'][name]['sha256'] or sha(current)!=inventory['sources'][name]['sha256']:
            raise ValueError('CPU unrealize source identity differs')
        if before.split(b'#include',1)[0]!=current.split(b'#include',1)[0]:raise ValueError('CPU unrealize original notice differs')
    lifecycle_consumers = 6
    mpu_unit = inventory['includes'].get('target/arm/lqemu-arm-mpu-exit.inc')
    if mpu_unit:
        if (mpu_unit['object_count'] != 1 or mpu_unit['spdx'] != ['GPL-3.0-or-later'] or
            mpu_unit['sha256'] != sha((ROOT/'engine/integration/qemu-static/arm-mpu-exit.inc').read_bytes())):
            raise ValueError('ARM MPU lifecycle consumer is not the compiled own unit')
        lifecycle_consumers += 1
    for installed,own,count in [('include/lqemu/cpu-lifecycle.h','include/lqemu/cpu-lifecycle.h',lifecycle_consumers),
        ('lqemu-cpu-unrealize.inc','cpu-unrealize.inc',1),
        ('hw/core/lqemu-reset-handler-query.inc','reset-handler-query.inc',1),
        ('hw/arm/lqemu-armv7m-reset-exit.inc','armv7m-reset-exit.inc',1),
        ('migration/lqemu-vmstate-opaque-query.inc','vmstate-opaque-query.inc',1)]:
        item=inventory['includes'][installed]
        if item['object_count']!=count or item['spdx']!=['GPL-3.0-or-later'] or item['sha256']!=sha((ROOT/'engine/integration/qemu-static'/own).read_bytes()):
            raise ValueError('CPU unrealize compiled own source differs')
    driver=json.loads(contracts.read_text())
    modes=('released','reference','off','no-as','no-rcu','no-code','no-cpu','no-protocol','no-io')
    disabled_by_mode={'released':None,'reference':None,'off':'CPU_UNREALIZE','no-as':'CPU_AS_RELEASE',
        'no-rcu':'RCU_STOP','no-code':'TCG_RELEASE','no-cpu':'CPU_TCG_RELEASE',
        'no-protocol':'DRAIN_THROUGH_IO','no-io':'IO_CLEANUP'}
    if not driver['passed'] or len(driver['cases'])!=len(modes) or driver['fixtureSha256']!=sha(Path(__file__).with_name('test_cpu_unrealize.py').read_bytes()):
        raise ValueError('CPU unrealize driver identity differs')
    for case,mode in zip(driver['cases'],modes):
        path=Path(case['report']); report=json.loads(path.read_text()); producer=accepted if mode=='reference' else identity
        expected_fixture='engine/benchmarks/lib/'+('stm32-stop-protocol.mjs' if mode in modes[:4] else 'stm32-transport-release.mjs')
        if case['fixture']!=expected_fixture:raise ValueError('CPU unrealize fixture coverage differs')
        for flag in ('CPU_UNREALIZE','CPU_AS_RELEASE','RCU_STOP','TCG_RELEASE','CPU_TCG_RELEASE','DRAIN_THROUGH_IO','IO_CLEANUP'):
            if case['environment'].get('LASECSIMUL_LQEMU_'+flag)!=('0' if disabled_by_mode[mode]==flag else '1'):
                raise ValueError('CPU unrealize prerequisite control differs')
        if (case['mode']!=mode or sha(path.read_bytes())!=case['reportSha256'] or not report['passed'] or
            report['fixtureSha256']!=sha((ROOT/case['fixture']).read_bytes()) or report['coreSha256']!=sha(core.read_bytes()) or
            any(not c.get('passed') for c in report['checks']) or any(report['binary'][k]!=producer[k] for k in identity)):
            raise ValueError('CPU unrealize report producer differs: '+mode)
        logs=report.get('stoppedLogs') or [item['logs'] for item in report['instances']]
        if report['rounds']!=6 or len(logs)!=(8 if mode in modes[:4] else 7):raise ValueError('CPU unrealize reload coverage differs')
        for log in logs:
            markers=['CPU TCG resources retired','CPU registrations retired cpus=1 reset=1 vmstate=2 gdbArrays=1 listed=0; RCU completion required',
                'RCU callbacks drained and thread joined; pending=0','CPU registrations quiescent cpus=1 listed=0 reset=0 vmstate=0 gdbArrays=0; parent objects retained']
            if mode=='released':
                positions=[log.find(marker) for marker in markers]
                if any(log.count(marker)!=1 for marker in markers) or positions!=sorted(positions):raise ValueError('CPU unrealize completion/order differs')
            elif 'CPU registrations retired' in log or 'CPU registrations quiescent' in log:raise ValueError('CPU unrealize control unexpectedly retired')
            elif mode!='reference' and 'CPU registrations retained cpus=1 realized=1 reset=1 vmstate=2 gdbArrays=1' not in log:raise ValueError('CPU unrealize retained state missing')
    config=assertion_configuration(exe.parent,inventory['sources']['cpu-target.c']['objects'])
    return {'passed':True,'scope':'CPU registration retirement only; full composition/runtime acceptance pending',
        **identity,'coreSha256':sha(core.read_bytes()),'inventorySha256':sha(inventory_path.read_bytes()),
        'contractsSha256':sha(contracts.read_bytes()),'cpuObjectsRetained':True,
        'instancesRetired':8,'resetHandlersRemoved':8,'vmstateRegistrationsRemoved':16,'gdbArraysFreed':8,**config}

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('source','inventory','exe','core','reference','acceptance','contracts','output'):parser.add_argument('--'+name,type=Path,required=True)
    args=parser.parse_args()
    result=verify(args.source,args.inventory,args.exe,args.core,args.reference,args.acceptance,args.contracts)
    args.output.write_text(json.dumps(result,indent=2)+'\n')
    print('CPU registration retirement verified; complete profile acceptance pending')
