"""Bind debug retirement to real GDB requests, compiled code and owner order.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from stage_mcu_profile import ROOT, sha
from stage_fiber_exit import once
from verify_cpu_work import assertion_configuration


def verify(source, inventory_path, exe, core, reference, acceptance, contracts):
    inventory = json.loads(inventory_path.read_text())
    accepted = json.loads(acceptance.read_text())
    old = json.loads((reference/'inventory.json').read_text())
    if not accepted['passed'] or sha((reference/'inventory.json').read_bytes()) != accepted['inventorySha256']:
        raise ValueError('CPU debug frozen inventory differs')
    identity = {'exeSha256': sha(exe.read_bytes()), 'dllSha256': sha(exe.with_name('lqemu-arm.dll').read_bytes())}
    prior = {key: sha((reference/name).read_bytes()) for name, key in
             [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]}
    if any(prior[key] != accepted[key] for key in prior):
        raise ValueError('CPU debug frozen producer differs')
    base = ROOT/'engine/integration/qemu-static'
    for installed, own, count in [('include/lqemu/cpu-debug-exit.h', 'include/lqemu/cpu-debug-exit.h', 4),
                                  ('lqemu-cpu-debug-exit.inc', 'cpu-debug-exit.inc', 1),
                                  ('target/arm/lqemu-cpu-debug-arm.inc', 'cpu-debug-arm.inc', 1),
                                  ('accel/tcg/lqemu-cpu-debug-stop.inc', 'cpu-debug-stop.inc', 1)]:
        item = inventory['includes'][installed]
        if item['object_count'] != count or item['spdx'] != ['GPL-3.0-or-later'] or item['sha256'] != sha((base/own).read_bytes()):
            raise ValueError('CPU debug compiled own unit differs: '+installed)
    for name in ('cpu-common.c', 'accel/tcg/tcg-accel-ops-rr.c', 'system/lqemu-dll.c', 'target/arm/cpu.c'):
        if sha((source/name).read_bytes()) != inventory['sources'][name]['sha256'] or sha((reference/name).read_bytes()) != old['sources'][name]['sha256']:
            raise ValueError('CPU debug source identity differs: '+name)
        code = once((source/name).read_text(), '\n#include "lqemu/cpu-debug-exit.h"', '')
        if name == 'cpu-common.c': code = once(code, '\n#include "lqemu-cpu-debug-exit.inc"\n', '')
        if name == 'target/arm/cpu.c': code = once(code, '\n#include "lqemu-cpu-debug-arm.inc"\n', '')
        if name == 'system/lqemu-dll.c': code = once(code, '\n        lqemu_cpu_debug_report();', '')
        if name == 'accel/tcg/tcg-accel-ops-rr.c':
            code = once(code, '\n#include "lqemu-cpu-debug-stop.inc"', '')
            code = once(code, '\n        lqemu_cpu_debug_cleanup(cpu);', '')
        if code != (reference/name).read_text():
            raise ValueError('CPU debug boundary changed unrelated source: '+name)
    driver = json.loads(contracts.read_text())
    modes = ('released', 'normal', 'reference', 'off', 'no-protocol', 'no-io')
    if not driver['passed'] or driver['fixtureSha256'] != sha((base/'test_cpu_debug_exit.py').read_bytes()) or [c['mode'] for c in driver['cases']] != list(modes):
        raise ValueError('CPU debug driver identity/coverage differs')
    for case in driver['cases']:
        mode = case['mode']; path = Path(case['report']); report = json.loads(path.read_text())
        expected = mode in ('released', 'normal'); trace = mode != 'reference'; selftest = mode == 'released'
        producer = prior if mode == 'reference' else identity
        if (not report['passed'] or report['rounds'] != 6 or len(report['instances']) != 6 or
            len(report['checks']) != (45 if expected else 39 if trace else 33) or
            sha(path.read_bytes()) != case['reportSha256'] or report['fixtureSha256'] != sha((ROOT/'engine/benchmarks/lib/stm32-debug-exit.mjs').read_bytes()) or
            report['coreSha256'] != sha(core.read_bytes()) or any(report['binary'][key] != producer[key] for key in producer) or
            any(not c.get('passed') for c in report['checks']) or (report['expected'], report['trace'], report['selftest']) != (expected, trace, selftest)):
            raise ValueError('CPU debug runtime/producer differs: '+mode)
        for flag, disabled in [('CPU_DEBUG_RELEASE', 'off'), ('CPU_DEBUG_SELFTEST', 'normal'),
                               ('DRAIN_THROUGH_IO', 'no-protocol'), ('IO_CLEANUP', 'no-io')]:
            if case['environment'].get('LASECSIMUL_LQEMU_'+flag) != ('0' if mode == disabled else '1'):
                raise ValueError('CPU debug prerequisite control differs')
        for index, instance in enumerate(report['instances']):
            if index % 2:
                resumed = instance.get('resumed')
                if not resumed or resumed['after']['mcuVirtualNs'] <= resumed['before']['mcuVirtualNs']:
                    raise ValueError('GDB continue did not prove guest clock advancement')
            if instance['responses'] != ['OK', 'OK']: raise ValueError('actual GDB points not installed')
            log = instance['logs']
            if not trace:
                if 'CPU debug storage retired' in log: raise ValueError('historical debug producer changed')
                continue
            freed = 4 if selftest else 1
            marker = (f'CPU debug storage observed cpus=1 retired=1 freedBreakpoints={freed} freedWatchpoints={freed} remainingBreakpoints=0 remainingWatchpoints=0 hits=0 clearedAliases={2 if selftest else 0} remainingAliases=0 unsupported=0'
                      if expected else 'CPU debug storage observed cpus=1 retired=0 freedBreakpoints=0 freedWatchpoints=0 remainingBreakpoints=1 remainingWatchpoints=1 hits=0 clearedAliases=0 remainingAliases=0 unsupported=0')
            if log.count(marker) != 1: raise ValueError('actual debug ownership differs')
            if expected:
                markers = ['I/O services cleaned', 'CPU work drained', 'CPU debug storage retired',
                           'vcpu fiber exited', 'CPU debug storage observed', 'CPU TCG resources retired']
                positions = [log.find(m) for m in markers]
                if any(log.count(m) != 1 for m in markers) or positions != sorted(positions):
                    raise ValueError('debug cleanup does not precede TLB retirement on owner')
                if log.count('CPU debug repeated cleanup selftest passed') != int(selftest):
                    raise ValueError('debug repeated cleanup mode differs')
            elif 'CPU debug storage retired' in log: raise ValueError('debug cleanup ran without prerequisites')
    owner = driver['ownerPaths']; owner_path = Path(owner['report']); owner_report = json.loads(owner_path.read_text())
    if (not owner_report['passed'] or owner_report['rounds'] != 2 or owner_report['initialTimesNs'] != [0, 0] or
        sha(owner_path.read_bytes()) != owner['reportSha256'] or owner_report['coreSha256'] != sha(core.read_bytes()) or
        owner_report['fixtureSha256'] != sha((ROOT/'engine/benchmarks/lib/stm32-stop-protocol.mjs').read_bytes()) or
        any(owner_report['binary'][key] != identity[key] for key in identity) or
        any(not c.get('passed') for c in owner_report['checks']) or len(owner_report['stoppedLogs']) != 4):
        raise ValueError('unexecuted/paused/running owner evidence differs')
    for log in owner_report['stoppedLogs']:
        markers = ['CPU debug storage retired breakpoints=3 watchpoints=3 aliases=2 hit=0 owner=1 tlbLive=1 pending=0',
                   'CPU debug repeated cleanup selftest passed', 'vcpu fiber exited',
                   'CPU debug storage observed cpus=1 retired=1 freedBreakpoints=3 freedWatchpoints=3 remainingBreakpoints=0 remainingWatchpoints=0 hits=0 clearedAliases=2 remainingAliases=0 unsupported=0']
        positions = [log.find(m) for m in markers]
        if any(log.count(m) != 1 for m in markers) or positions != sorted(positions):
            raise ValueError('initial owner/debug cleanup state differs')
    configurations = [assertion_configuration(exe.parent, inventory['sources'][name]['objects'])
                      for name in ('cpu-common.c', 'target/arm/cpu.c')]
    return {'passed': True, 'scope': 'CPU debug lists/ARM aliases only; full profile acceptance pending', **identity,
            'coreSha256': sha(core.read_bytes()), 'inventorySha256': sha(inventory_path.read_bytes()),
            'contractsSha256': sha(contracts.read_bytes()), 'gdbInstances': 36, 'normalModePointsFreed': 12,
            'selftestModePointsFreed': 48, 'gdbTargetAliasesCleared': 12, 'cpuObjectsRetained': True,
            'ownerPathInstances': 4, 'unexecutedInitialCovered': True, 'ownerPathsAliasesCleared': 8,
            'historicalDebugPointerStateObserved': False, 'assertionsEnabled': all(c['cpuWorkAssertionsEnabled'] for c in configurations)}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'inventory', 'exe', 'core', 'reference', 'acceptance', 'contracts', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    result = verify(args.source, args.inventory, args.exe, args.core, args.reference, args.acceptance, args.contracts)
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print('CPU debug storage retirement verified; complete profile acceptance pending')
