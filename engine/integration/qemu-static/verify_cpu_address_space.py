"""Verify distinct CPU-AS retirement heads and replay both reference witnesses.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import subprocess
from stage_mcu_profile import ROOT, sha
from stage_fiber_exit import once


def verify(args, inventory, identity):
    if not all((args.cpu_address_space_reference_contracts, args.cpu_address_space_reference_component,
                args.cpu_address_space_reference_dir, args.cpu_address_space_reference_acceptance)):
        raise ValueError('CPU address-space reference incomplete')
    directory = args.cpu_address_space_reference_dir
    acceptance = json.loads(args.cpu_address_space_reference_acceptance.read_text())
    raw = (directory/'inventory.json').read_bytes()
    if not acceptance['passed'] or sha(raw) != acceptance['inventorySha256']:
        raise ValueError('CPU address-space baseline inventory changed')
    old_inventory = json.loads(raw)
    for name, key in [('lqemu-arm.dll', 'dllSha256'), ('qemu-system-arm.exe', 'exeSha256')]:
        if sha((directory/name).read_bytes()) != acceptance[key]: raise ValueError('CPU-AS baseline binary changed')
    before = json.loads(args.cpu_address_space_reference_contracts.read_text())
    current = json.loads(args.cpu_address_space_contracts.read_text())
    component = json.loads(args.cpu_address_space_reference_component.read_text())
    fixture = ROOT/'engine/integration/qemu-static/cpu-address-space-test.c'
    original_probe = directory/fixture.name
    if sha(original_probe.read_bytes()) != before['fixtureSha256']:
        raise ValueError('frozen CPU-AS probe source changed')
    if original_probe.read_bytes() != (ROOT/'engine/integration/qemu-static/reference/cpu-address-space-before-drain.c').read_bytes():
        raise ValueError('archived CPU-AS probe differs from the frozen project reference')
    old_wait = ('        int64_t until = g_get_monotonic_time() + 5000000;\n'
                '        while (!qatomic_read(&freed) && g_get_monotonic_time() < until) g_usleep(1000);')
    new_wait = ('        /* The standard drain drops BQL so the callback thread can complete. */\n'
                '        drain_call_rcu();')
    prior = ROOT/'engine/integration/qemu-static/reference/cpu-address-space-before-owner-barrier.c'
    if once(original_probe.read_text(), old_wait, new_wait) != prior.read_text():
        raise ValueError('frozen intermediate CPU-AS probe differs')
    # Reverse only the owner-servicing additions. Every original RCU identity,
    # duplicate-node and live-callback assertion must remain byte-for-byte.
    corrected = fixture.read_text()
    corrected = once(corrected, '#include "sysemu/cpus.h"\n', '')
    start = corrected.index('static unsigned owner_barriers;')
    end = corrected.index('void __real_call_rcu1', start)
    barrier = corrected[start:end]
    if ('__real_memory_listener_unregister(listener);' not in barrier or
        'run_on_cpu(first_cpu, owner_barrier, RUN_ON_CPU_HOST_PTR(&owner_barriers));' not in barrier or
        'CHECK(current_cpu == cpu && qemu_cpu_is_self(cpu) && !cpu->running);' not in barrier):
        raise ValueError('CPU-AS barrier does not service the actual owner')
    corrected = corrected[:start] + corrected[end:]
    corrected = once(corrected,
        '    /* Service initialization work on the real owner, without running guest\n'
        '     * instructions. BQL is released by the synchronous queue wait. */\n'
        '    run_on_cpu(cpu, owner_barrier, RUN_ON_CPU_HOST_PTR(&owner_barriers));',
        '    /* No firmware is run. Discard initialization-only asynchronous work so\n'
        '     * this queue-identity probe cannot later execute an old CPU-AS update. */\n'
        '    qemu_mutex_lock(&cpu->work_mutex);\n    free_queued_cpu_work(cpu);\n    qemu_mutex_unlock(&cpu->work_mutex);')
    corrected = once(corrected, '    CHECK(owner_barriers == 2);\n', '')
    corrected = once(corrected,
        '    printf("CPU address-space owner barriers: completed=%u initial=1 unregister=1\\n", owner_barriers);\n    fflush(stdout);\n', '')
    if corrected != prior.read_text(): raise ValueError('CPU-AS probe changed beyond owner-servicing corrections')
    for report, producer, duplicate, checks in [(before, acceptance, 1, 7), (current, identity, 0, 12),
                                               (component, identity, 1, 10)]:
        if (not report['passed'] or report['returncode'] or report['submissions'] != 2 or
            report['duplicates'] != duplicate or report['checks'] != checks or
            report['retired'] != 1-duplicate or report['freed'] != 1-duplicate or
            report['expectedDuplicate'] != bool(duplicate) or
            any(report[key] != producer[key] for key in ('dllSha256', 'exeSha256'))):
            raise ValueError('CPU-AS queue identity/producer/ordered completion differs')
    if (current['producerMode'] != 'current' or component['producerMode'] != 'reference-physmem-component' or
        any(r['fixtureSha256'] != sha(fixture.read_bytes()) for r in (current, component))):
        raise ValueError('CPU-AS probe mode/source differs')
    old_source = (directory/'system/physmem.c').read_bytes()
    if (sha(old_source) != old_inventory['sources']['system/physmem.c']['sha256'] or
        component['referencePhysmemSha256'] != sha(old_source) or
        sha((args.exe.parent/'lqemu-cpu-address-space-reference-physmem.obj').read_bytes()) != component['referencePhysmemObjectSha256']):
        raise ValueError('reconstructed physical-backend witness source/object changed')
    installed = (args.source/'system/physmem.c').read_bytes()
    if old_source.split(b'#include', 1)[0] != installed.split(b'#include', 1)[0]:
        raise ValueError('physical backend original license preamble changed')
    name = 'system/lqemu-cpu-address-space-retire.inc'
    own = inventory['includes'][name]
    if (name in old_inventory['includes'] or own['object_count'] != 1 or
        own['spdx'] != ['GPL-3.0-or-later'] or own['historical_contributions_clause'] or
        own['sha256'] != sha((ROOT/'engine/integration/qemu-static/cpu-address-space-retire.inc').read_bytes())):
        raise ValueError('CPU-AS deferred-free helper not compiled from owned source')
    if sha((directory/'lqemu-cpu-address-space-test.exe').read_bytes()) != before['executableSha256']:
        raise ValueError('archived unsafe probe executable changed')
    # The archived executable has a demonstrated callback lifetime defect.
    # Preserve its evidence, but replay the old physical backend with the
    # repaired harness instead of re-executing a use-after-free.
    for executable, report in [(args.exe.parent/'lqemu-cpu-address-space-test.exe', current),
        (args.exe.parent/'lqemu-cpu-address-space-reference-component-test.exe', component)]:
        if sha(executable.read_bytes()) != report['executableSha256']:
            raise ValueError('CPU-AS probe executable changed')
        run = subprocess.run([str(executable), '-M', 'stm32f405-simul', '-S', '-nodefaults',
            '-display', 'none', '-monitor', 'none', '-serial', 'null'], cwd=executable.parent,
            capture_output=True, text=True, timeout=30)
        marker = re.search(r'CPU address-space retirement: checks=(\d+) submissions=(\d+) duplicates=(\d+) retired=(\d+) freed=(\d+)', run.stdout+run.stderr)
        if (run.returncode or not marker or list(map(int, marker.groups())) !=
            [report[k] for k in ('checks', 'submissions', 'duplicates', 'retired', 'freed')]):
            raise ValueError('CPU-AS queue probe no longer reproduces recorded behavior')
        if report.get('ownerBarriersCompleted') != 2 or 'CPU address-space owner barriers: completed=2 initial=1 unregister=1' not in run.stdout:
            raise ValueError('CPU-AS actual owner barriers not completed')
    return {'cpuAddressSpaceEmbeddedRcuHeadNotRequeued': True,
        'cpuAddressSpaceStorageFreeUsesSeparateRcuNode': True,
        'cpuAddressSpaceFrozenOracleReplayed': False, 'cpuAddressSpaceUnsafeFrozenOraclePreserved': True,
        'cpuAddressSpaceReferenceComponentReplayed': True, 'cpuAddressSpaceOwnerBarriersCompleted': 2,
        'cpuAddressSpaceLiveRcuCompletionObserved': True,
        'cpuAddressSpaceContractsSha256': sha(args.cpu_address_space_contracts.read_bytes()),
        'cpuAddressSpaceReferenceContractsSha256': sha(args.cpu_address_space_reference_contracts.read_bytes()),
        'cpuAddressSpaceReferenceComponentSha256': sha(args.cpu_address_space_reference_component.read_bytes()),
        'cpuAddressSpaceProbeDoesNotApproveActiveCpuTeardown': True}
