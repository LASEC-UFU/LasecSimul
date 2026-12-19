"""Bind MPU retirement to compiled own units, actual producers and controls.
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
        raise ValueError('MPU frozen inventory differs')
    identity = {'exeSha256': sha(exe.read_bytes()), 'dllSha256': sha(exe.with_name('lqemu-arm.dll').read_bytes())}
    prior = {key: sha((reference/name).read_bytes()) for name, key in
             [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]}
    if any(prior[key] != accepted[key] for key in prior):
        raise ValueError('MPU frozen producer differs')
    base = ROOT/'engine/integration/qemu-static'
    for installed, own, count in [('target/arm/lqemu-arm-mpu-exit.inc', 'arm-mpu-exit.inc', 1),
                                  ('lqemu-cpu-mpu-exit.inc', 'cpu-mpu-exit.inc', 1),
                                  ('lqemu-cpu-unrealize.inc', 'cpu-unrealize.inc', 1),
                                  ('include/lqemu/cpu-lifecycle.h', 'include/lqemu/cpu-lifecycle.h', 7)]:
        item = inventory['includes'][installed]
        if item['object_count'] != count or item['spdx'] != ['GPL-3.0-or-later'] or item['sha256'] != sha((base/own).read_bytes()):
            raise ValueError('MPU compiled own unit differs: ' + installed)
    for name in ('target/arm/cpu.c', 'cpu-target.c'):
        if sha((source/name).read_bytes()) != inventory['sources'][name]['sha256'] or sha((reference/name).read_bytes()) != old['sources'][name]['sha256']:
            raise ValueError('MPU source identity differs: ' + name)
    arm = (source/'target/arm/cpu.c').read_text()
    if 'target/arm/lqemu-cpu-debug-arm.inc' in inventory['includes']:
        for installed, own, count in [('target/arm/lqemu-cpu-debug-arm.inc', 'cpu-debug-arm.inc', 1),
                                      ('include/lqemu/cpu-debug-exit.h', 'include/lqemu/cpu-debug-exit.h', 4)]:
            item = inventory['includes'][installed]
            if item['object_count'] != count or item['spdx'] != ['GPL-3.0-or-later'] or item['sha256'] != sha((base/own).read_bytes()):
                raise ValueError('MPU later debug boundary is not the compiled own unit')
        arm = once(arm, '\n#include "lqemu/cpu-debug-exit.h"', '')
        arm = once(arm, '\n#include "lqemu-cpu-debug-arm.inc"\n', '')
    arm = once(arm,
               '#include "qemu/osdep.h"\n#include "lqemu/cpu-lifecycle.h"\n#include "qemu/main-loop.h"', '#include "qemu/osdep.h"')
    arm = once(arm, '\n#include "lqemu-arm-mpu-exit.inc"\n', '')
    if arm != (reference/'target/arm/cpu.c').read_text() or (source/'cpu-target.c').read_text() != (reference/'cpu-target.c').read_text():
        raise ValueError('MPU boundary changed unrelated CPU source')
    retirement = once((source/'lqemu-cpu-unrealize.inc').read_text(), '\n#include "lqemu-cpu-mpu-exit.inc"', '')
    retirement = once(retirement, '\n    lqemu_cpu_mpu_report(rcu_joined);', '')
    header = once((source/'include/lqemu/cpu-lifecycle.h').read_text(), 'size_t lqemu_arm_mpu_storage(CPUState *cpu, bool release);\n', '')
    if retirement != (reference/'lqemu-cpu-unrealize.inc').read_text() or header != (reference/'include/lqemu/cpu-lifecycle.h').read_text():
        raise ValueError('MPU boundary changed unrelated registration retirement')
    driver = json.loads(contracts.read_text())
    disabled = {'released': None, 'reference': None, 'off': 'ARM_MPU_RELEASE', 'no-unrealize': 'CPU_UNREALIZE',
                'no-as': 'CPU_AS_RELEASE', 'no-rcu': 'RCU_STOP', 'no-code': 'TCG_RELEASE',
                'no-cpu': 'CPU_TCG_RELEASE', 'no-protocol': 'DRAIN_THROUGH_IO', 'no-io': 'IO_CLEANUP'}
    if not driver['passed'] or driver['fixtureSha256'] != sha((base/'test_arm_mpu_exit.py').read_bytes()) or [c['mode'] for c in driver['cases']] != list(disabled):
        raise ValueError('MPU driver identity/coverage differs')
    for case in driver['cases']:
        mode = case['mode']
        path = Path(case['report'])
        report = json.loads(path.read_text())
        producer = prior if mode == 'reference' else identity
        expected = 8 if mode in ('released', 'reference', 'off') else 7
        fixture = 'engine/benchmarks/lib/' + ('stm32-stop-protocol.mjs' if expected == 8 else 'stm32-transport-release.mjs')
        if (case['fixture'] != fixture or not report['passed'] or report['rounds'] != 6 or sha(path.read_bytes()) != case['reportSha256'] or
            report['fixtureSha256'] != sha((ROOT/fixture).read_bytes()) or report['coreSha256'] != sha(core.read_bytes()) or
            any(report['binary'][key] != producer[key] for key in producer) or any(not c.get('passed') for c in report['checks'])):
            raise ValueError('MPU producer/runtime differs: ' + mode)
        for flag in ('ARM_MPU_RELEASE', 'CPU_UNREALIZE', 'CPU_AS_RELEASE', 'RCU_STOP', 'TCG_RELEASE',
                     'CPU_TCG_RELEASE', 'DRAIN_THROUGH_IO', 'IO_CLEANUP'):
            if case['environment'].get('LASECSIMUL_LQEMU_'+flag) != ('0' if disabled[mode] == flag else '1'):
                raise ValueError('MPU prerequisite control differs: ' + mode)
        logs = report.get('stoppedLogs') or [item['logs'] for item in report['instances']]
        if len(logs) != expected or case['instances'] != expected:
            raise ValueError('MPU reload coverage differs')
        for log in logs:
            released = 'ARM MPU storage released cpus=1 bytes=96 remaining=0; CPU objects retained'
            if mode == 'released':
                markers = ['RCU callbacks drained and thread joined; pending=0', released,
                           'ARM MPU repeated cleanup selftest passed', 'CPU registrations quiescent']
                positions = [log.find(marker) for marker in markers]
                if any(log.count(marker) != 1 for marker in markers) or positions != sorted(positions):
                    raise ValueError('MPU completion/RCU order differs')
            elif 'ARM MPU storage released' in log or (mode != 'reference' and
                  'ARM MPU storage retained cpus=1 knownBytes=96 supported=1' not in log):
                raise ValueError('MPU control did not preserve actual table storage')
    config = assertion_configuration(exe.parent, inventory['sources']['target/arm/cpu.c']['objects'])
    return {'passed': True, 'scope': 'PMSAv7 table storage; complete profile/runtime acceptance pending',
            **identity, 'coreSha256': sha(core.read_bytes()), 'inventorySha256': sha(inventory_path.read_bytes()),
            'contractsSha256': sha(contracts.read_bytes()), 'instancesReleased': 8, 'bytesReleased': 768,
            'cpuObjectsRetained': True, 'historicalMpuPointerStateObserved': False,
            'assertionsEnabled': config['cpuWorkAssertionsEnabled'],
            'compileCommandSha256': config['cpuWorkCompileCommandSha256']}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'inventory', 'exe', 'core', 'reference', 'acceptance', 'contracts', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    result = verify(args.source, args.inventory, args.exe, args.core, args.reference, args.acceptance, args.contracts)
    args.output.write_text(json.dumps(result, indent=2)+'\n')
    print('PMSAv7 storage retirement verified; complete profile acceptance pending')
