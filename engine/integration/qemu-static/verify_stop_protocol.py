"""Bind two-phase stop to owner servicing, native timeout/retry and old peers.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
import subprocess
from pathlib import Path
from stage_mcu_profile import ROOT, sha
from verify_cpu_work import assertion_configuration
from test_stop_protocol_native import INPUTS, REFERENCE, run_cases


def verify(args, inventory, identity):
    names = ('normal', 'native', 'reference_dir', 'reference_acceptance', 'interop', 'legacy')
    if not all(getattr(args, 'stop_protocol_'+name) for name in names):
        raise ValueError('two-phase stop producer evidence incomplete')
    directory = args.stop_protocol_reference_dir
    accepted = json.loads(args.stop_protocol_reference_acceptance.read_text())
    raw = (directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw) != accepted['inventorySha256']:
        raise ValueError('two-phase stop reference inventory changed')
    old = json.loads(raw)
    for name, key in [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256'),
                      ('lasecsimul-core.exe', 'coreSha256')]:
        if sha((directory/name).read_bytes()) != accepted[key]: raise ValueError('two-phase stop frozen binary changed')
    for name in ('cpu-common.c', 'system/lqemu-dll.c', 'system/simuliface.c',
                 'system/vnext_b.c', 'accel/tcg/tcg-accel-ops-rr.c'):
        before, current = (directory/name).read_bytes(), (args.source/name).read_bytes()
        if sha(before) != old['sources'][name]['sha256'] or before.split(b'#include',1)[0] != current.split(b'#include',1)[0]:
            raise ValueError('two-phase stop retained source/notice differs')
    unrealize = inventory['includes'].get('lqemu-cpu-unrealize.inc')
    extra_consumer = 0
    if unrealize:
        if unrealize['object_count'] != 1 or unrealize['sha256'] != sha((ROOT/'engine/integration/qemu-static/cpu-unrealize.inc').read_bytes()):
            raise ValueError('CPU unrealize protocol consumer not compiled from owned source')
        extra_consumer = 1
    for name, own, consumers in [('include/lqemu/stop-protocol.h','include/lqemu/stop-protocol.h',4+extra_consumer),
        ('accel/tcg/lqemu-stop-protocol.inc','stop-protocol.inc',1),
        ('lqemu-cpu-cleanup-probe.inc','cpu-cleanup-probe.inc',1)]:
        item = inventory['includes'][name]
        if (name in old['includes'] or item['object_count'] != consumers or item['spdx'] != ['GPL-3.0-or-later'] or
            item['sha256'] != sha((ROOT/'engine/integration/qemu-static'/own).read_bytes())):
            raise ValueError('two-phase stop unit/interface not compiled from owned source')
    def read(path, producer, core, fixture):
        report = json.loads(path.read_text())
        if (not report['passed'] or report['coreSha256'] != core or report['fixtureSha256'] != sha((ROOT/fixture).read_bytes()) or
            any(not c.get('passed') for c in report['checks']) or
            any(report['binary'][key] != producer[key] for key in ('dllSha256','exeSha256'))):
            raise ValueError('two-phase stop report identity/checks differ: '+str(path))
        return report
    for path, probes in [(args.stop_protocol_lifecycle, True), (args.stop_protocol_normal, False)]:
        report = read(path, identity, identity['coreSha256'], 'engine/benchmarks/lib/stm32-stop-protocol.mjs')
        if (report['rounds'] != 6 or len(report['stoppedLogs']) != 8 or report['probes'] != probes or
            report['initialTimesNs'] != [0,0] or report['requested'] !=
            {'DRAIN_THROUGH_IO':True, 'DRAIN_THROUGH_IO_SELFTEST':probes, 'IO_CLEANUP':True}):
            raise ValueError('two-phase stop initial/reload/probe modes incomplete')
        for log in report['stoppedLogs']:
            markers = ['CPU owner parked for I/O cleanup; guest execution stopped',
                *(['I/O cleanup CPU request phase=1 returned=1'] if probes else []),
                'I/O services cleaned transport=vnext timers=0 doorbellWatch=0 vmHandler=0',
                *(['I/O cleanup CPU request phase=2 returned=1'] if probes else []),
                'CPU work drained', 'vcpu fiber exited; RCU reader detached',
                'I/O cleanup and CPU owner detach synchronized', 'RCU callbacks drained and thread joined; pending=0',
                'TCG executable cache released', 'TCG contexts released']
            positions = [log.find(marker) for marker in markers]
            if any(log.count(marker) != 1 for marker in markers) or positions != sorted(positions):
                raise ValueError('two-phase stop owner/I/O/RCU order or completion differs')
            if (not probes and 'I/O cleanup CPU request' in log) or 'CPU work drain selftest async=2 exclusive=1 synchronous=1 returned=1 pending=0' not in log:
                raise ValueError('two-phase stop final owner servicing differs')
        created = [line.rsplit('thread=',1)[1] for line in report['lifecycle'] if 'fibra criada' in line]
        finished = [line.rsplit('thread=',1)[1] for line in report['lifecycle'] if 'fibra finalizada' in line]
        if len(created) != 8 or created != finished or sum('main thread joined' in line for line in report['lifecycle']) != 8:
            raise ValueError('two-phase stop changed native owner or omitted a native join')
    native = json.loads(args.stop_protocol_native.read_text())
    reference_source = subprocess.run(['git','show',REFERENCE+':'+INPUTS[0]],cwd=ROOT,capture_output=True,check=True).stdout
    if (not native['passed'] or native['referenceCommit'] != REFERENCE or native['coreSha256'] != identity['coreSha256'] or
        native['fixtureSha256'] != sha((ROOT/'engine/integration/qemu-static/test_stop_protocol_native.py').read_bytes()) or
        native['referenceSourceSha256'] != sha(reference_source) or
        any(native['inputs'][name] != sha((ROOT/name).read_bytes()) for name in INPUTS) or
        sha(Path(native['fakeDll']).read_bytes()) != native['fakeDllSha256']):
        raise ValueError('native timeout/retry fixture/producer changed')
    runs = native['runs']
    if any(sha(Path(run['executable']).read_bytes()) != run['executableSha256'] for run in runs):
        raise ValueError('native timeout/retry executable changed')
    replay = run_cases(Path(runs[0]['executable']), Path(runs[1]['executable']))
    if any(a['returncode'] != b['returncode'] for a,b in zip(runs,replay)):
        raise ValueError('native timeout/retry replay differs')
    interop = json.loads(args.stop_protocol_interop.read_text())
    if (not interop['passed'] or len(interop['runs']) != 3 or
        interop['fixtureSha256'] != sha((ROOT/'engine/integration/qemu-static/test_stop_protocol_interop.py').read_bytes())):
        raise ValueError('stop protocol interop fixture changed')
    for run, mode in zip(interop['runs'], ('old-core','old-dll','missing-cleanup')):
        path = Path(run['report'])
        if (run['mode'] != mode or run['reportSha256'] != sha(path.read_bytes()) or
            run['environment']['LASECSIMUL_LQEMU_DRAIN_THROUGH_IO'] != '1' or
            run['environment']['LASECSIMUL_LQEMU_IO_CLEANUP'] != ('0' if mode == 'missing-cleanup' else '1')):
            raise ValueError('stop protocol interop environment/evidence differs')
        report = read(path, accepted if mode == 'old-dll' else identity,
            accepted['coreSha256'] if mode == 'old-core' else identity['coreSha256'],
            'engine/benchmarks/lib/stm32-fiber-exit.mjs')
        if (report['rounds'] != 6 or len(report['stoppedLogs']) != 8 or
            report['ioCleanupRequested'] != (mode != 'missing-cleanup') or
            any('CPU owner parked' in log or 'I/O cleanup CPU request' in log for log in report['stoppedLogs'])):
            raise ValueError('unsupported stop protocol incorrectly entered')
    legacy = read(args.stop_protocol_legacy, identity, identity['coreSha256'],
        'engine/benchmarks/lib/stm32-legacy-cleanup.mjs')
    if legacy['rounds'] != 6 or len(legacy['logs']) != 6: raise ValueError('legacy stop protocol coverage incomplete')
    for log in legacy['logs']:
        markers = ['CPU owner parked', 'I/O cleanup CPU request phase=1 returned=1',
            'I/O services cleaned before transport unmap', 'I/O cleanup CPU request phase=2 returned=1',
            'CPU work drained', 'vcpu fiber exited', 'I/O cleanup and CPU owner detach synchronized']
        positions = [log.find(marker) for marker in markers]
        if -1 in positions or positions != sorted(positions): raise ValueError('legacy transport unmapped before owner completion')
    config = assertion_configuration(args.exe.parent, inventory['sources']['accel/tcg/tcg-accel-ops-rr.c']['objects'])
    return {**{'stopProtocol'+k.removeprefix('cpuWork'):v for k,v in config.items()},
        'stopProtocolOwnerRequestsReturnedAcrossIoCleanup':16, 'stopProtocolInitialVirtualTimeNs':[0,0],
        'stopProtocolWithoutIoProbesCompared':True, 'stopProtocolNativeTimeoutAndRetryReplayed':True,
        'stopProtocolOlderHostAndLibraryCompared':True, 'stopProtocolRequiresIoCleanup':True,
        'stopProtocolLegacyNeverExecutedInstances':6, 'stopProtocolAllCpuWorkProducersClosed':False,
        **{'stopProtocolEvidence'+name.title()+'Sha256':sha(getattr(args,'stop_protocol_'+name).read_bytes())
            for name in ('lifecycle','normal','native','interop','legacy')}}
