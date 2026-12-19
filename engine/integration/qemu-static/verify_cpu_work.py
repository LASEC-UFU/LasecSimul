"""Bind owner-thread CPU work service to compiled code and real caller completion.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import shlex
import subprocess
from stage_mcu_profile import ROOT, sha


def assertion_configuration(build, linked):
    entries = [e for e in json.loads((build/'compile_commands.json').read_text())
               if e.get('output', '').replace('\\', '/') in linked]
    if len(entries) != 1: raise ValueError('linked CPU work compiler command not unique')
    entry = entries[0]
    original = entry.get('arguments') or shlex.split(entry['command'])
    command = []
    i = 0
    while i < len(original):
        if original[i] in ('-o', '-MF', '-MQ', '-MT'):
            i += 2
            continue
        if original[i] not in ('-c', '-MD', '-MMD', '-MP'): command.append(original[i])
        i += 1
    run = subprocess.run([*command, '-E', '-dM'], cwd=entry['directory'], capture_output=True, text=True, check=True)
    macros = set(re.findall(r'^#define\s+(\w+)', run.stdout, re.M))
    assertion = re.search(r'^#define assert\([^)]*\)\s+(.+)$', run.stdout, re.M)
    if (not {'_WIN32', 'LQEMU_LIBRARY'} <= macros or 'NDEBUG' in macros or
        not assertion or 'assert' not in assertion[1]):
        raise ValueError('CPU work selftest assertions or native library configuration disabled')
    return {'cpuWorkCompileCommandSha256': sha(json.dumps(original).encode()),
            'cpuWorkAssertMacroSha256': sha(assertion[1].encode()), 'cpuWorkAssertionsEnabled': True}


def verify(args, inventory, identity):
    if not all((args.cpu_work_default, args.cpu_work_reference, args.cpu_work_reference_dir,
                args.cpu_work_reference_acceptance)):
        raise ValueError('CPU work producer evidence incomplete')
    directory = args.cpu_work_reference_dir
    accepted = json.loads(args.cpu_work_reference_acceptance.read_text())
    raw = (directory/'inventory.json').read_bytes()
    if not accepted['passed'] or sha(raw) != accepted['inventorySha256']:
        raise ValueError('CPU work reference inventory changed')
    old_inventory = json.loads(raw)
    for name, key in [('qemu-system-arm.exe', 'exeSha256'), ('lqemu-arm.dll', 'dllSha256')]:
        if sha((directory/name).read_bytes()) != accepted[key]: raise ValueError('CPU work reference binary changed')
    for name in ('cpu-common.c', 'accel/tcg/tcg-accel-ops-rr.c'):
        before = (directory/name).read_bytes()
        current = (args.source/name).read_bytes()
        if (sha(before) != old_inventory['sources'][name]['sha256'] or
            before.split(b'#include', 1)[0] != current.split(b'#include', 1)[0]):
            raise ValueError('CPU work source identity/original notice differs')
    for installed, project, consumers in [
        ('lqemu-cpu-work-drain.inc', 'cpu-work-drain.inc', 1),
        ('include/lqemu/cpu-work.h', 'include/lqemu/cpu-work.h', 2)]:
        item = inventory['includes'][installed]
        if (installed in old_inventory['includes'] or item['object_count'] != consumers or
            item['spdx'] != ['GPL-3.0-or-later'] or item['historical_contributions_clause'] or
            item['sha256'] != sha((ROOT/'engine/integration/qemu-static'/project).read_bytes())):
            raise ValueError('CPU work unit/interface not compiled from owned source')
    fixture = sha((ROOT/'engine/benchmarks/lib/stm32-fiber-exit.mjs').read_bytes())
    def read(path, producer, expected, probe):
        report = json.loads(path.read_text())
        if (not report['passed'] or report['rounds'] != 6 or len(report['stoppedLogs']) != 8 or
            report['fixtureSha256'] != fixture or report['coreSha256'] != identity['coreSha256'] or
            not report['expectMainJoin'] or report['expectCpuWorkDrain'] != expected or
            report['cpuWorkSelftest'] != probe or any(not c.get('passed') for c in report['checks']) or
            any(report['binary'][key] != producer[key] for key in ('dllSha256', 'exeSha256'))):
            raise ValueError('CPU work lifecycle coverage/identity differs')
        return report
    positive = read(args.cpu_work_lifecycle, identity, True, True)
    default = read(args.cpu_work_default, identity, True, False)
    before = read(args.cpu_work_reference, accepted, False, True)
    if any('CPU work drained' in log or 'CPU work drain selftest' in log for log in before['stoppedLogs']):
        raise ValueError('CPU work reference unexpectedly contains new instrumentation')
    for report in (positive, default):
        if 'CPU work drained' in report['stoppedLogs'][0]: raise ValueError('never-started fiber falsely claimed as drained')
        for log in report['stoppedLogs'][1:]:
            marker = re.findall(r'CPU work drained initial=(\d+) synchronous=(\d+) exclusive=(\d+) observedPending=(\d+)', log)
            if len(marker) != 1 or int(marker[0][3]) != 0: raise ValueError('CPU work snapshot/drain incomplete')
            if log.find('CPU work drained') > log.find('vcpu fiber exited'): raise ValueError('CPU work served after owner exit')
            selftest = 'CPU work drain selftest async=2 exclusive=1 synchronous=1 returned=1 pending=0'
            if report['cpuWorkSelftest']:
                initial, sync, exclusive, _ = map(int, marker[0])
                if initial < 3 or sync < 1 or exclusive < 1 or selftest not in log:
                    raise ValueError('CPU work synchronous/exclusive/nested completion missing')
            elif 'CPU work drain selftest' in log: raise ValueError('CPU work selftest ran in normal mode')
    return {**assertion_configuration(args.exe.parent, inventory['sources']['cpu-common.c']['objects']),
        'cpuWorkOwnerDrainBeforeFiberExit': True, 'cpuWorkSynchronousCallersReturned': 7,
        'cpuWorkSelftestCallbacksCompleted': 28, 'cpuWorkDefaultModeCompared': True,
        'cpuWorkLifecycleSha256': sha(args.cpu_work_lifecycle.read_bytes()),
        'cpuWorkDefaultLifecycleSha256': sha(args.cpu_work_default.read_bytes()),
        'cpuWorkReferenceLifecycleSha256': sha(args.cpu_work_reference.read_bytes()),
        'cpuWorkReferenceIsCompatibilityControlOnly': True,
        'cpuWorkNeverStartedFiberNotServiced': True, 'cpuWorkProducersClosed': False}
