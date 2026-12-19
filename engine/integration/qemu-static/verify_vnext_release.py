"""Bind mapped-view/handle retirement to independently probed Windows objects.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
from stage_mcu_profile import ROOT, sha
from verify_cpu_work import assertion_configuration


def verify(args, inventory, identity):
    if not args.vnext_release_reference_dir or not args.vnext_release_reference_acceptance:
        raise ValueError('transport release reference evidence incomplete')
    directory = args.vnext_release_reference_dir
    accepted = json.loads(args.vnext_release_reference_acceptance.read_text())
    raw = (directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw) != accepted['inventorySha256']:
        raise ValueError('transport release reference inventory changed')
    old = json.loads(raw)
    for name,key in [('qemu-system-arm.exe','exeSha256'),('lqemu-arm.dll','dllSha256')]:
        if sha((directory/name).read_bytes()) != accepted[key]: raise ValueError('transport release reference binary changed')
    for name in ('system/vnext_b.c','system/lqemu-dll.c'):
        before,current = (directory/name).read_bytes(),(args.source/name).read_bytes()
        if sha(before) != old['sources'][name]['sha256'] or before.split(b'#include',1)[0] != current.split(b'#include',1)[0]:
            raise ValueError('transport release retained source/notice differs')
    for name,own,consumers in [('system/lqemu-vnext-release.inc','vnext-release.inc',1),
        ('include/lqemu/vnext-lifecycle.h','include/lqemu/vnext-lifecycle.h',2)]:
        item=inventory['includes'][name]
        if (name in old['includes'] or item['object_count'] != consumers or item['spdx'] != ['GPL-3.0-or-later'] or
            item['sha256'] != sha((ROOT/'engine/integration/qemu-static'/own).read_bytes())):
            raise ValueError('transport release unit not compiled from owned source')
    driver=json.loads(args.vnext_release_objects.read_text())
    if (not driver['passed'] or len(driver['cases']) != 7 or
        driver['fixtureSha256'] != sha((ROOT/'engine/integration/qemu-static/test_vnext_release.py').read_bytes())):
        raise ValueError('transport object driver coverage/identity differs')
    disabled_by_mode={'released':None,'normal':'TRANSPORT_RELEASE_SELFTEST','reference':None,
        'off':'TRANSPORT_RELEASE','no-rcu':'RCU_STOP','no-protocol':'DRAIN_THROUGH_IO','no-io':'IO_CLEANUP'}
    fixture=sha((ROOT/'engine/benchmarks/lib/stm32-transport-release.mjs').read_bytes())
    probe=sha((ROOT/'engine/integration/qemu-static/probe_windows_transport.py').read_bytes())
    for case,(mode,disabled) in zip(driver['cases'],disabled_by_mode.items()):
        path=Path(case['report']); report=json.loads(path.read_text()); producer=accepted if mode=='reference' else identity
        expected=mode in ('released','normal')
        if (case['mode'] != mode or case['reportSha256'] != sha(path.read_bytes()) or not report['passed'] or
            report['rounds'] != 6 or len(report['instances']) != 7 or report['expectedReleased'] != expected or
            report['expectedSelftest'] != (mode != 'normal') or report['fixtureSha256'] != fixture or
            report['probeSha256'] != probe or report['coreSha256'] != identity['coreSha256'] or
            any(not check.get('passed') for check in report['checks']) or
            any(report['binary'][key] != producer[key] for key in ('dllSha256','exeSha256'))):
            raise ValueError('transport object report coverage/producer differs: '+mode)
        for flag in ('TRANSPORT_RELEASE','TRANSPORT_RELEASE_SELFTEST','DRAIN_THROUGH_IO','IO_CLEANUP','RCU_STOP'):
            value=flag != disabled
            if report['requested'][flag] != value or case['environment']['LASECSIMUL_LQEMU_'+flag] != ('1' if value else '0'):
                raise ValueError('transport release prerequisite control differs')
        names_seen=set()
        for instance in report['instances']:
            names,log=instance['names'],instance['logs']
            root=names['mapping'].removesuffix('-mapping')
            if (not root.startswith('LasecSimul-vnextb-') or names['core'] != root+'-artifact-to-core' or
                names['artifact'] != root+'-core-to-artifact' or any(name in names_seen for name in names.values()) or
                f"[LQEMU_HOST_OBJECTS] mapping={names['mapping']} core={names['core']} artifact={names['artifact']}" not in log):
                raise ValueError('transport probe did not select distinct actual launch objects')
            names_seen.update(names.values())
            if set(instance['before']) != {'mapping','coreEvent','artifactEvent'} or set(instance['after']) != set(instance['before']):
                raise ValueError('transport probe omitted a kernel object')
            if (any(row != {'exists':True,'error':0} for row in instance['before'].values()) or
                any(row != {'exists':not expected,'error':2 if expected else 0} for row in instance['after'].values())):
                raise ValueError('transport kernel lifetime differs: '+mode)
            marker='vNext transport released views=1 handles=3 active=0 references=0'
            if log.count(marker) != int(expected): raise ValueError('transport release accounting differs from kernel lifetime')
            if expected:
                markers=['I/O cleanup and CPU owner detach synchronized','RCU callbacks drained and thread joined; pending=0',
                    'owned MMIO released',marker]
                positions=[log.find(m) for m in markers]
                if -1 in positions or positions != sorted(positions): raise ValueError('transport released before final owner/RCU/MMIO retirement')
                if log.count('vNext transport repeated release views=0 handles=0') != int(mode=='released'):
                    raise ValueError('transport release optional repeat test differs')
            elif mode=='no-rcu' and 'RCU callbacks drained and thread joined' in log:
                raise ValueError('missing-RCU control unexpectedly joined')
    config=assertion_configuration(args.exe.parent,inventory['sources']['system/vnext_b.c']['objects'])
    return {**{'vnextTransport'+key.removeprefix('cpuWork'):value for key,value in config.items()},
        'vnextTransportWindowsViewsReleased':14,'vnextTransportOwnedHandlesClosed':42,
        'vnextTransportKernelObjectsAbsentAfterStop':42,'vnextTransportReferenceAndPrerequisiteControlInstances':35,
        'vnextTransportNormalAndRepeatSelftestCompared':True,'vnextTransportAfterRcuOwnerAndMmioCompletion':True,
        'vnextTransportObjectsSha256':sha(args.vnext_release_objects.read_bytes()),
        'vnextTransportCoreTraceSourceSha256':sha((ROOT/'core/src/mcu/qemu/QemuProcessManager.cpp').read_bytes()),
        'vnextTransportStartupFailureAndLinuxCleanupNotVerified':True}
