"""Bind CPU-AS producer removal, owner fences and real RCU storage release.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
from stage_mcu_profile import ROOT, sha
from verify_cpu_work import assertion_configuration


def verify(args,inventory,identity):
    if not args.cpu_as_exit_reference_dir or not args.cpu_as_exit_reference_acceptance:
        raise ValueError('CPU-AS exit reference evidence incomplete')
    directory=args.cpu_as_exit_reference_dir
    accepted=json.loads(args.cpu_as_exit_reference_acceptance.read_text())
    raw=(directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw)!=accepted['inventorySha256']:
        raise ValueError('CPU-AS exit frozen inventory changed')
    old=json.loads(raw)
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((directory/name).read_bytes())!=accepted[key]:raise ValueError('CPU-AS exit frozen binary changed')
    for name in ('system/physmem.c','system/lqemu-dll.c','accel/tcg/tcg-accel-ops-rr.c'):
        before,current=(directory/name).read_bytes(),(args.source/name).read_bytes()
        if sha(before)!=old['sources'][name]['sha256'] or before.split(b'#include',1)[0]!=current.split(b'#include',1)[0]:
            raise ValueError('CPU-AS exit source identity/notice changed')
    for name,own,count in [('include/lqemu/cpu-address-space-exit.h','include/lqemu/cpu-address-space-exit.h',3),
        ('system/lqemu-cpu-address-space-exit.inc','cpu-address-space-exit.inc',1)]:
        item=inventory['includes'][name]
        if (name in old['includes'] or item['object_count']!=count or item['spdx']!=['GPL-3.0-or-later'] or
            item['sha256']!=sha((ROOT/'engine/integration/qemu-static'/own).read_bytes())):
            raise ValueError('CPU-AS exit interface/unit not compiled from owned source')
    driver=json.loads(args.cpu_as_exit_contracts.read_text())
    if (not driver['passed'] or len(driver['cases'])!=8 or
        driver['fixtureSha256']!=sha((ROOT/'engine/integration/qemu-static/test_cpu_address_space_exit.py').read_bytes())):
        raise ValueError('CPU-AS exit driver coverage/identity differs')
    modes={'released':None,'reference':None,'off':'CPU_AS_RELEASE','no-rcu':'RCU_STOP',
        'no-code':'TCG_RELEASE','no-cpu':'CPU_TCG_RELEASE','no-protocol':'DRAIN_THROUGH_IO','no-io':'IO_CLEANUP'}
    for case,(mode,disabled) in zip(driver['cases'],modes.items()):
        path=Path(case['report']); report=json.loads(path.read_text()); producer=accepted if mode=='reference' else identity
        lifecycle=mode in ('released','reference','off')
        fixture='engine/benchmarks/lib/'+('stm32-stop-protocol.mjs' if lifecycle else 'stm32-transport-release.mjs')
        if (case['mode']!=mode or case['fixture']!=fixture or case['reportSha256']!=sha(path.read_bytes()) or
            not report['passed'] or report['fixtureSha256']!=sha((ROOT/fixture).read_bytes()) or report['rounds']!=6 or
            report['coreSha256']!=identity['coreSha256'] or any(not c.get('passed') for c in report['checks']) or
            any(report['binary'][key]!=producer[key] for key in ('dllSha256','exeSha256'))):
            raise ValueError('CPU-AS exit report producer/checks differ: '+mode)
        for flag in ('CPU_AS_RELEASE','RCU_STOP','TCG_RELEASE','CPU_TCG_RELEASE','DRAIN_THROUGH_IO','IO_CLEANUP'):
            if case['environment']['LASECSIMUL_LQEMU_'+flag]!=('0' if flag==disabled else '1'):
                raise ValueError('CPU-AS exit prerequisite control differs')
        if lifecycle:
            logs=report['stoppedLogs']
            if len(logs)!=8 or report['initialTimesNs']!=[0,0]:raise ValueError('CPU-AS exit initial/reload coverage differs')
        else:
            if len(report['instances'])!=7:raise ValueError('CPU-AS exit prerequisite reload coverage differs')
            expected=('CPU address-space retirement refused: RCU/TCG/CPU prerequisites required'
                if mode=='no-rcu' else 'CPU address spaces retained cpus=1 spaces=1 arrays=1 aliases=1')
            if report['expectedLog']!=expected:raise ValueError('CPU-AS exit negative observation not awaited')
            logs=[item['logs'] for item in report['instances']]
        for log in logs:
            retired=re.findall(r'CPU address spaces retired cpus=(\d+) spaces=(\d+) ownerBarriers=(\d+) pendingBeforeBarrier=(\d+); RCU completion required',log)
            freed=re.findall(r'CPU address spaces released callbacks=(\d+) spaces=(\d+) arrays=(\d+) aliases=(\d+)',log)
            if mode=='released':
                if retired!=[('1','1','1','1')] or freed!=[('1','1','1','0')]:
                    raise ValueError('CPU-AS listener fence/storage completion incomplete')
                markers=['I/O cleanup CPU request phase=2 returned=1','CPU address spaces retired',
                    'CPU work drained','vcpu fiber exited','I/O cleanup and CPU owner detach synchronized',
                    'CPU TCG resources retired','RCU callbacks drained and thread joined; pending=0',
                    'CPU address spaces released','owned MMIO released','vNext transport released']
                positions=[log.find(marker) for marker in markers]
                if -1 in positions or positions!=sorted(positions):raise ValueError('CPU-AS retire/fence/RCU/transport order differs')
            else:
                if retired or freed:raise ValueError('CPU-AS exit ran without requested prerequisites')
                if mode not in ('reference','no-rcu') and 'CPU address spaces retained cpus=1 spaces=1 arrays=1 aliases=1' not in log:
                    raise ValueError('CPU-AS exit control did not retain observed live slots')
                if mode=='no-rcu' and 'CPU address-space retirement refused: RCU/TCG/CPU prerequisites required' not in log:
                    raise ValueError('CPU-AS exit missing-RCU refusal not observed')
    config=assertion_configuration(args.exe.parent,inventory['sources']['system/physmem.c']['objects'])
    return {**{'cpuAddressSpaceExit'+key.removeprefix('cpuWork'):value for key,value in config.items()},
        'cpuAddressSpaceExitPrimaryInstances':8,'cpuAddressSpaceExitOwnerBarriersCompleted':8,
        'cpuAddressSpaceExitObservedPendingCommitsBeforeBarrier':8,'cpuAddressSpaceExitStorageCallbacksCompleted':8,
        'cpuAddressSpaceExitArraysReleased':8,'cpuAddressSpaceExitAliasesCleared':8,
        'cpuAddressSpaceExitOffModeLiveInstances':8,'cpuAddressSpaceExitPrerequisiteControlInstances':35,
        'cpuAddressSpaceExitReferenceIsCompatibilityOnly':True,
        'cpuAddressSpaceExitAllCpuWorkProducersClosed':False,'cpuAddressSpaceExitCpuObjectsAndRamRetained':True,
        'cpuAddressSpaceExitContractsSha256':sha(args.cpu_as_exit_contracts.read_bytes())}
