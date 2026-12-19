"""Bind context retirement, its prerequisite matrix and actual build configuration.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import shlex
import subprocess
from stage_mcu_profile import ROOT, sha


def configuration(build, linked_objects):
    entries = [e for e in json.loads((build/'compile_commands.json').read_text())
               if e['file'].replace('\\', '/').endswith('/tcg/tcg.c') and
               e.get('output', '').replace('\\', '/') in linked_objects]
    if len(entries) != 1: raise ValueError('actual linked TCG compiler invocation not unique')
    entry = entries[0]
    original = entry.get('arguments') or shlex.split(entry['command'])
    command = []
    i = 0
    while i < len(original):
        token = original[i]
        if token in ('-o', '-MF', '-MQ', '-MT'):
            i += 2
            continue
        if token not in ('-c', '-MD', '-MMD', '-MP'): command.append(token)
        i += 1
    run = subprocess.run([*command, '-E', '-dM'], cwd=entry['directory'],
                         capture_output=True, text=True, check=True)
    macros = set(re.findall(r'^#define\s+(\w+)', run.stdout, re.M))
    if not {'_WIN32', '__x86_64__', 'LQEMU_LIBRARY'} <= macros or macros & {
        'CONFIG_USER_ONLY', 'CONFIG_PLUGIN', 'CONFIG_TCG_INTERPRETER'}:
        raise ValueError('context retirement configuration not the tested native Windows MCU library')
    return sha(json.dumps(original).encode())


def verify(args, inventory, identity):
    paths = [args.tcg_context_reference_lifecycle, args.tcg_context_reference_dir,
        args.tcg_context_reference_acceptance, args.tcg_context_off, args.tcg_context_no_rcu,
        args.tcg_context_no_code, args.tcg_context_no_cpu]
    if not all(paths): raise ValueError('TCG context baseline/matrix incomplete')
    baseline = json.loads(args.tcg_context_reference_acceptance.read_text())
    directory = args.tcg_context_reference_dir
    raw = (directory/'inventory.json').read_bytes()
    if not baseline['passed'] or sha(raw) != baseline['inventorySha256']:
        raise ValueError('TCG context baseline inventory changed')
    for name, key in [('lqemu-arm.dll', 'dllSha256'), ('qemu-system-arm.exe', 'exeSha256')]:
        if sha((directory/name).read_bytes()) != baseline[key]: raise ValueError('TCG context baseline binary changed')
    name = 'tcg/lqemu-tcg-context-exit.inc'
    own = inventory['includes'][name]
    if (name in json.loads(raw)['includes'] or own['object_count'] != 1 or
        own['spdx'] != ['GPL-3.0-or-later'] or own['historical_contributions_clause'] or
        own['sha256'] != sha((ROOT/'engine/integration/qemu-static/tcg-context-exit.inc').read_bytes())):
        raise ValueError('context retirement not compiled from the owned unit')
    fixture = sha((ROOT/'engine/benchmarks/lib/stm32-fiber-exit.mjs').read_bytes())
    def read(path, producer, rounds, expected):
        report = json.loads(path.read_text())
        if (not report['passed'] or report['rounds'] != rounds or report['fixtureSha256'] != fixture or
            report['coreSha256'] != identity['coreSha256'] or not report['expectMainJoin'] or
            report['expectContextRelease'] != expected or len(report['stoppedLogs']) != rounds+2 or
            any(report['binary'][key] != producer[key] for key in ('dllSha256', 'exeSha256'))):
            raise ValueError('TCG context lifecycle coverage/producer differs: '+str(path))
        if not all(c.get('passed') for c in report['checks']): raise ValueError('TCG context lifecycle checks incomplete')
        return report
    before = read(args.tcg_context_reference_lifecycle, baseline, 6, False)
    if not before['contextReleaseRequested']: raise ValueError('old producer was not probed with context flag')
    current = read(args.tcg_context_lifecycle, identity, 6, True)
    if not all(current[key] for key in ('contextReleaseRequested', 'contextSelftest', 'rcuStop', 'tcgRelease', 'cpuTcgRelease')):
        raise ValueError('TCG context positive prerequisites missing')
    measured = []
    for index, log in enumerate(current['stoppedLogs']):
        marker = re.findall(r'TCG contexts released contexts=(\d+) pools=(\d+) tables=(\d+) knownBytes=(\d+)', log)
        if len(marker) != 1: raise ValueError('context release accounting not unique')
        contexts, pools, tables, count = map(int, marker[0])
        if contexts != int(index != 0) or count <= 0: raise ValueError('context instance accounting differs')
        order = ['RCU callbacks drained and thread joined', 'TCG executable cache released', 'TCG contexts released']
        if index: order = ['TCG owner context detached', 'vcpu fiber exited'] + order
        positions = [log.find(s) for s in order]
        if min(positions) < 0 or positions != sorted(positions): raise ValueError('context teardown order differs')
        if not all(s in log for s in ('TCG context shared-storage selftest passed',
                                     'TCG context repeated cleanup selftest passed')):
            raise ValueError('context ownership/idempotence selftests missing')
        measured.append({'contexts': contexts, 'pools': pools, 'tables': tables, 'knownBytes': count})
    reports = [before]
    for path, key in [(args.tcg_context_off, 'contextReleaseRequested'), (args.tcg_context_no_rcu, 'rcuStop'),
                      (args.tcg_context_no_code, 'tcgReleaseRequested'), (args.tcg_context_no_cpu, 'cpuTcgReleaseRequested')]:
        report = read(path, identity, 2, False)
        if any(report[other] != (other != key) for other in ('contextReleaseRequested', 'rcuStop',
                                                          'tcgReleaseRequested', 'cpuTcgReleaseRequested')):
            raise ValueError('context negative case did not disable exactly one prerequisite')
        reports.append(report)
    for report in reports:
        if any(any(marker in log for marker in ('TCG contexts released', 'TCG context shared-storage selftest',
                                               'TCG owner context detached')) for log in report['stoppedLogs']):
            raise ValueError('context retirement ran in reference or without prerequisites')
    return {'tcgContextStorageRetirementExperimental': True, 'tcgContextReleaseAccounting': measured,
        'tcgContextLifecycleSha256': sha(args.tcg_context_lifecycle.read_bytes()),
        'tcgContextReferenceLifecycleSha256': sha(args.tcg_context_reference_lifecycle.read_bytes()),
        'tcgContextPrerequisiteCases': 4, 'tcgContextCompileCommandSha256': configuration(args.exe.parent,
            inventory['sources']['tcg/tcg.c']['objects']),
        'tcgContextUnsupportedBackendsAndModuleUnloadNotApproved': True}
