"""Bind zero-unit EXIT/order controls and shared Core regressions; text only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, save, sha


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('hosts', 'exit', 'pairs', 'core', 'mixed', 'native')
    for name in (*names, 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--diagnostic', type=Path, action='append', default=[])
    args = parser.parse_args()
    paths = {name: getattr(args, name).resolve() for name in names}
    reports = {name: json.loads(path.read_text()) for name, path in paths.items()}
    for name, report in reports.items():
        assert report['passed'], name
        for group in ('inputs', 'protected', 'external', 'artifacts', 'executables', 'dependencyHashes', 'generated', 'tools'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, group, path)
        commands = report.get('commands', [])
        if name == 'hosts':
            commands = report['build'] + report['runs']
        for row in commands:
            assert row['returncode'] == row.get('expected', 0), (name, row)
            log = paths[name].parent/row.get('log', row.get('name', '')+'.log')
            assert log.exists(), log
            if 'logSha256' in row:
                assert sha(log) == row['logSha256'], log
    hosts, exits, pairs, core, mixed, native = (reports[name] for name in names)
    epoch_path = paths['hosts'].parent/'epoch.json'
    assert sha(epoch_path) == hosts['epochSha256']
    epoch = json.loads(epoch_path.read_text())
    for path, digest in {**epoch['inputs'], **epoch['external']}.items():
        assert sha(path) == digest, path
    for build in hosts['buildState'].values():
        for path, digest in build['objects'].items():
            assert sha(path) == digest, path
    assert hosts['planned'] and hosts['smoke'] and len(hosts['runs']) == 24
    assert exits['inputs'][str(paths['hosts'])] == sha(paths['hosts'])
    assert pairs['inputs'][str(paths['hosts'])] == sha(paths['hosts'])
    assert exits['exitProcesses'] == len(exits['runs']) == 336
    assert exits['firmwareSessions'] == 2016 and len(exits['commands']) == 385
    assert exits['testOnlyForwardingProvider'] and not exits['nativeProviderRebuilt']
    assert exits['maximumConsecutiveZeroUnits'] == 16
    assert len(exits['controls']) == 32

    def trace(text):
        assert 'SERVICE_IDLE cohorts=3 sessions=6 cyclesAccounted=1 mappingsReleased=1 terminalClosed=1' in text
        assert 'quarantined' not in text and 'shutdown failed' not in text
        return re.search(r'SERVICE_IDLE .* trace=(.+)', text).group(1).strip()

    def exit_log(row):
        log = paths['exit'].parent/row['log']
        assert sha(log) == row['logSha256']
        text = log.read_text()
        assert trace(text) == row['trace']
        stats = re.findall(r'HOST_EXIT_STATS core=(\d+) runs=(\d+) injected=(\d+) nativeZeroExits=(\d+) nativeFrontiers=(\d+)', text)
        assert [list(s) for s in stats] == row['statistics'] and len(stats) == 6
        assert sum(int(s[2]) for s in stats) == row['injected'] == 3*(row['burst'] if row['control'] else 0)
        return text, stats

    bindings = {}
    shapes = {(control, burst) for control, burst in ((0, 1), (1, 1), (17, 1), (3, 1), (19, 1), (1, 3), (17, 3))}
    groups = {}
    for row in exits['runs']:
        exit_log(row)
        assert row['same'] and not row['frontier'] and not row['stall']
        key = (row['chip'], row['mode'])
        assert bindings.setdefault(key, row['trace']) == row['trace']
        group = (row['compiler'], row['chip'], row['mode'], row['planned'])
        groups.setdefault(group, set()).add((row['control'], row['burst']))
    assert len(bindings) == 12 and len(groups) == 48
    assert all(value == shapes for value in groups.values())
    frontier_groups = {}
    counts = {'frontier-yields': 0, 'unpatched-reorders': 0, 'bounded-stall-retired': 0}
    for row in exits['controls']:
        assert row['detected']
        kind = row['kind']; counts[kind] += 1
        if kind == 'unpatched-reorders':
            exit_log(row['baseline'])
            assert len(row['cases']) == 2
            for case in row['cases']:
                exit_log(case)
            assert any(case['trace'] != row['baseline']['trace'] for case in row['cases'])
            continue
        text, stats = exit_log(row)
        results = re.findall(r'IDLE_CORE round=\d+ core=(\d+) status=(-?\d+) cycles=(\d+) instructions=(\d+) rejoins=\d+ retries=(\d+)', text)
        assert len(results) == 6
        if kind == 'frontier-yields':
            # Each core's retries exclude injected FRONTIERs. A mere trace
            # difference in the other injected core would not prove this.
            for core_id in ('0', '1'):
                assert [int(r[4]) for r in results if r[0] == core_id] == [int(s[3]) for s in stats if s[0] == core_id]
            key = (row['compiler'], row['chip'], row['planned'])
            frontier_groups.setdefault(key, []).append(row['trace'] != bindings[(row['chip'], 'systick')])
        else:
            assert kind == 'bounded-stall-retired'
            assert text.count('HOST_EXIT_STALL bounded=1 core=0 noGuestUnits=1') == 3
            bad = [r for r in results if r[0] == '0']
            assert len(bad) == 3 and all(int(r[1]) < 0 and r[2:] == ('0', '0', '16') for r in bad)
    assert counts == {'frontier-yields': 16, 'unpatched-reorders': 8, 'bounded-stall-retired': 8}
    assert len(frontier_groups) == 8 and all(len(g) == 2 and any(g) for g in frontier_groups.values())
    assert len(pairs['pairs']) == 144 and len(pairs['runs']) == 288 and pairs['logicalSessions'] == 1728
    assert pairs['reusedExecutables'] and not pairs['compiled']
    for row in pairs['pairs']:
        assert row['equal'] and row['trace'] == bindings[(row['chip'], row['mode'])]
    pair_keys = set()
    for row in pairs['runs']:
        log = paths['pairs'].parent/(row['label']+'.log')
        assert row['returncode'] == 0 and sha(log) == row['logSha256']
        compiler, chip, factor, mode = row['label'].split('-', 3)
        mode = mode.removesuffix('-planned').removesuffix('-baseline')
        assert trace(log.read_text()) == bindings[(chip, mode)]
        pair_keys.add((compiler, chip, factor, mode, row['planned']))
    assert len(pair_keys) == 288
    assert len(core['runs']) == 168 and core['regressionProcesses'] == 280
    assert sum(row['name'].startswith('regression-') for row in core['commands']) == 280
    assert core['gpioProcesses'] == 48 and core['gpioEpochPairs'] == 144 and core['gpioFirmwareExecutions'] == 288
    gpio_traces = {}
    for row in core['runs']:
        log = paths['core'].parent/row['log']
        assert row['passed'] and sha(log) == row['logSha256']
        if row.get('kind') in ('gpio', 'irq'):
            prefix = 'GPIO TRACE ' if row['kind'] == 'gpio' else 'TRACE '
            value = '\n'.join(line for line in log.read_text().splitlines() if line.startswith(prefix))
            assert value
            key = (row['kind'], row['model'])
            assert gpio_traces.setdefault(key, value) == value
    assert len(gpio_traces) == 4
    assert sha(native['provider']) == native['providerSha256'] == core['providerSha256']
    for item in native['runtimeDependencies'].values():
        assert sha(item['path']) == item['sha256']
    assert native['checkedProvider'] and native['maxCores'] == 2
    assert mixed['cycles'] == 3 and mixed['peers'] == 2 and len(mixed['rows']) == 7
    assert mixed['samples'] == mixed['peerSamples'] == 168 and mixed['fences'] == mixed['peerFences'] == 42
    assert len(mixed['negatives']) == 2 and all(row['detected'] for row in mixed['negatives'])
    assert all(row['samples'] == mixed['rows'][0]['samples'] for row in mixed['rows'])
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    entries = []
    with ZipFile(out/'evidencia-texto.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        def add(path, name, accepted):
            raw = path.read_bytes(); raw.decode('utf-8'); assert b'\0' not in raw, path
            archive.writestr(name, raw)
            entries.append(dict(path=name, source=str(path), sha256=hashlib.sha256(raw).hexdigest(), bytes=len(raw), accepted=accepted))
        for name, source in paths.items():
            (out/(name+'-report.json')).write_bytes(source.read_bytes())
            for path in sorted(source.parent.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log', '.rsp', '.ld', '.txt'):
                    add(path, name+'/'+path.name, True)
            own = source.parent/'own-sources'
            if own.exists():
                for path in sorted(own.rglob('*.txt')):
                    add(path, name+'/'+path.relative_to(source.parent).as_posix(), True)
        # The old clients are immutable controls, not current production
        # inputs. Preserve the exact old source snapshots bound by the runner.
        for filename in sorted(exits['inputs']):
            path = Path(filename)
            if 'own-sources' in path.parts:
                index = path.parts.index('own-sources')
                add(path, 'frozen-control/'+Path(*path.parts[index:]).as_posix(), False)
        for folder in args.diagnostic:
            for path in sorted(folder.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log'):
                    add(path, 'diagnostic/'+folder.name+'/'+path.name, False)
        for name in ('core/src/simulation/Scheduler.hpp', 'core/src/mcu/lqemu/CheckedCpuScheduler.cpp',
                'core/src/mcu/lqemu/CheckedCpuScheduler.hpp', 'core/test/core/mcu/CheckedCpuServiceIdleTest.cpp',
                'engine/tests/service_run_exit_control.c', 'engine/integration/qemu-static/test_service_run_exit.py',
                'engine/integration/qemu-static/test_esp_gpio_core.py', 'engine/integration/qemu-static/analyze_service_run_exit.py'):
            add(ROOT/name, 'source/'+name, True)
    save(out/'archive-index.json', entries)
    files = {p.name: sha(p) for p in sorted(out.iterdir()) if p.is_file()}
    save(out/'manifesto.json', dict(passed=True, scope='zero-unit host EXIT preserves logical guest turn; real service FRONTIER yields',
        campaigns={name: str(path) for name, path in paths.items()}, analyzer=str(Path(__file__).resolve()), analyzerSha256=sha(__file__),
        hostSmokeProcesses=24, injectedExitProcesses=336, injectedExitLogicalSessions=2016, frontierCases=16,
        frontierRetriesExcludeInjectedEvents=True, unpatchedReorderingGroups=8, boundedStallCases=8,
        maximumConsecutiveZeroUnits=16, armIdlePairs=144, armIdleProcesses=288, armIdleLogicalSessions=1728,
        xtensaProcesses=168, coreRegressionProcesses=280, mixedCases=7, mixedEpochs=21,
        mixedSamplesPerMcu=168, mixedFencesPerMcu=42, mixedNegativeControls=2,
        traceSha256={chip+'-'+mode: hashlib.sha256(value.encode()).hexdigest() for (chip, mode), value in bindings.items()},
        nativeProviderReusedByHash=True, nativeProviderSha256=native['providerSha256'],
        historicalExactExitSequenceProven=False, performanceAcceptance=False, fullAuditComplete=False, files=files))
    print(json.dumps(dict(passed=True, archiveEntries=len(entries), output=str(out))))


if __name__ == '__main__':
    main()
