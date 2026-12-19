"""Bind I/O cleanup to real reloads and GDB socket retirement.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from stage_mcu_profile import ROOT, sha


def verify(args, inventory, identity):
    required = ('off', 'reference', 'reference_dir', 'reference_acceptance',
                'sockets', 'reference_sockets', 'off_sockets', 'legacy', 'observer_control')
    if not all(getattr(args, 'io_cleanup_'+name) for name in required):
        raise ValueError('I/O cleanup producer coverage incomplete')
    observer = json.loads(args.io_cleanup_observer_control.read_text())
    if (not observer['passed'] or
        observer['fixtureSha256'] != sha((ROOT/'engine/tests/socket_close_observer_test.mjs').read_bytes()) or
        observer['observerSha256'] != sha((ROOT/'scripts/lib/socket-close-observer.mjs').read_bytes()) or
        [case['mode'] for case in observer['cases']] != ['legacy-with-data', 'drained-with-data', 'drained-open-peer', 'legacy-empty-eof']):
        raise ValueError('socket observer control identity/coverage differs')
    legacy_data, drained, open_peer, empty = observer['cases']
    if (legacy_data['before'] != {'closed': False, 'readableLength': 7} or
        legacy_data['afterDrain'] != {'closed': True, 'readableLength': 0} or
        drained['observation'] != {'closed': True, 'endSeen': True, 'receivedBytes': 7} or
        open_peer['beforePeerEnd'] != {'closed': False, 'endSeen': False, 'receivedBytes': 7} or
        open_peer['afterPeerEnd'] != {'closed': True, 'endSeen': True, 'receivedBytes': 7} or
        empty['observation'] != {'closed': True}):
        raise ValueError('socket observer must drain EOF without inventing open-peer closure')
    directory = args.io_cleanup_reference_dir
    accepted = json.loads(args.io_cleanup_reference_acceptance.read_text())
    raw = (directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw) != accepted['inventorySha256']:
        raise ValueError('I/O cleanup reference inventory changed')
    old = json.loads(raw)
    for name, key in [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]:
        if sha((directory/name).read_bytes()) != accepted[key]: raise ValueError('I/O cleanup reference binary changed')
    for name in ('system/simuliface.c', 'system/vnext_b.c', 'accel/tcg/tcg-accel-ops-rr.c'):
        before, current = (directory/name).read_bytes(), (args.source/name).read_bytes()
        if sha(before) != old['sources'][name]['sha256'] or before.split(b'#include', 1)[0] != current.split(b'#include', 1)[0]:
            raise ValueError('I/O cleanup source identity/notice differs')
    for installed, own in [('system/lqemu-simul-cleanup.inc', 'simul-cleanup.inc'),
                           ('system/lqemu-vnext-cleanup.inc', 'vnext-cleanup.inc')]:
        item = inventory['includes'][installed]
        if (installed in old['includes'] or item['object_count'] != 1 or item['spdx'] != ['GPL-3.0-or-later'] or
            item['sha256'] != sha((ROOT/'engine/integration/qemu-static'/own).read_bytes())):
            raise ValueError('I/O cleanup not compiled from the owned unit')
    lifecycle_fixture = sha((ROOT/'engine/benchmarks/lib/stm32-fiber-exit.mjs').read_bytes())
    socket_fixture = sha((ROOT/'engine/benchmarks/lib/stm32-io-cleanup.mjs').read_bytes())
    def read(path, producer, fixture):
        report = json.loads(path.read_text())
        if (not report['passed'] or report['fixtureSha256'] != fixture or report['coreSha256'] != identity['coreSha256'] or
            any(not c.get('passed') for c in report['checks']) or
            any(report['binary'][key] != producer[key] for key in ('dllSha256', 'exeSha256'))):
            raise ValueError('I/O cleanup report identity/checks differ: '+str(path))
        return report
    for path, producer, requested, expected in [
        (args.io_cleanup_lifecycle, identity, True, True),
        (args.io_cleanup_off, identity, False, False),
        (args.io_cleanup_reference, accepted, True, False)]:
        report = read(path, producer, lifecycle_fixture)
        if (report['rounds'] != 6 or len(report['stoppedLogs']) != 8 or not report['expectMainJoin'] or
            report['ioCleanupRequested'] != requested or report['expectIoCleanup'] != expected):
            raise ValueError('I/O cleanup lifecycle modes incomplete')
        for log in report['stoppedLogs']:
            marker = 'I/O services cleaned transport=vnext timers=0 doorbellWatch=0 vmHandler=0'
            if log.count(marker) != int(expected): raise ValueError('I/O cleanup marker coverage differs')
            if expected:
                if ('vcpu fiber exited' in log and log.index(marker) < log.index('vcpu fiber exited')):
                    raise ValueError('I/O cleanup ran before owner exit')
                if 'RCU callbacks drained' not in log or log.index(marker) > log.index('RCU callbacks drained'):
                    raise ValueError('I/O cleanup ran after RCU join')
    for path, producer, requested, expected, rounds in [
        (args.io_cleanup_sockets, identity, True, True, 6),
        (args.io_cleanup_off_sockets, identity, False, False, 1),
        (args.io_cleanup_reference_sockets, accepted, True, False, 1)]:
        report = read(path, producer, socket_fixture)
        if (report['rounds'] != rounds or len(report['instances']) != rounds or
            report['expectedClosed'] != expected or report['ioCleanupRequested'] != requested or
            report.get('socketObserverSha256') != sha((ROOT/'scripts/lib/socket-close-observer.mjs').read_bytes())):
            raise ValueError('I/O cleanup socket modes incomplete')
        for instance in report['instances']:
            if (instance['before'] != {'ok': False, 'error': 'EADDRINUSE'} or
                instance['beforeStopObservation']['closed'] or instance['beforeStopObservation']['receivedBytes'] <= 0 or
                instance['observation']['closed'] != expected or
                instance['connectionClosed'] != expected or instance['after']['ok'] != expected or
                (not expected and instance['after'].get('error') != 'EADDRINUSE')):
                raise ValueError('I/O cleanup GDB socket retirement differs')
    legacy = read(args.io_cleanup_legacy, identity,
        sha((ROOT/'engine/benchmarks/lib/stm32-legacy-cleanup.mjs').read_bytes()))
    if (legacy['rounds'] != 6 or len(legacy['logs']) != 6 or len(legacy['checks']) != 24 or
        any('I/O services cleaned before transport unmap; heartbeat=0 wakeHook=0' not in log
            or 'vcpu fiber exited' in log for log in legacy['logs'])):
        raise ValueError('legacy never-started transport cleanup not covered')
    return {'ioCleanupBeforeFinalRcuJoin': True, 'ioCleanupLifecycleInstances': 8,
        'ioCleanupObserverControlSha256': sha(args.io_cleanup_observer_control.read_bytes()),
        'ioCleanupSocketObserverDrainsFinalData': True,
        'ioCleanupGdbConnectionsClosed': 6, 'ioCleanupGdbPortReusedAcrossReloads': True,
        'ioCleanupOldProducerAndDisabledModeRetainSockets': True,
        'ioCleanupLegacyNeverStartedInstances': 6,
        'ioCleanupTransportMappingsRetained': True, 'ioCleanupAllCpuWorkProducersClosed': False,
        **{'ioCleanupEvidence'+name.title().replace('_', '')+'Sha256': sha(getattr(args, 'io_cleanup_'+name).read_bytes())
           for name in ('lifecycle', 'off', 'reference', 'sockets', 'reference_sockets', 'off_sockets', 'legacy')}}
