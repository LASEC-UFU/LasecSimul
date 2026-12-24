"""Verify the default elision gate and publish only text evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, save, sha
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('core', 'ordering', 'negative', 'benchmark', 'pairs', 'baseline')
    for name in (*names, 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    paths = {name: getattr(args, name).resolve() for name in names}
    reports = {name: json.loads(path.read_text()) for name, path in paths.items()}
    commands = {name: report['commands'] if 'commands' in report else json.loads((paths[name].parent/'commands.json').read_text())
                for name, report in reports.items()}
    for name, report in reports.items():
        assert report['passed'], name
        for group in ('inputs', 'protected', 'artifacts', 'external', 'tools'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, group, path)
        for row in commands[name]:
            expected = row.get('expectedReturncode', row.get('expected', 0))
            assert row['returncode'] in (expected if isinstance(expected, list) else [expected]), (name, row)
            log = paths[name].parent/row.get('log', row['name']+'.log')
            assert log.exists(), log
            assert sha(log) == row['logSha256'], log
    core, ordering, negative, benchmark, pairs, baseline = (reports[name] for name in names)
    assert len(core['runs']) == 168 and core['regressionProcesses'] == 280
    for row in core['runs']:
        assert row['passed'] and sha(paths['core'].parent/row['log']) == row['logSha256']
    assert len(ordering['cases']) == 384 and not ordering['mismatches']
    assert ordering['control'] == 'none' and ordering['sameBinary'] and ordering['defaultExercised'] and ordering['elisionObserved']
    assert ordering['modes'] == ['0', '1', 'default']
    assert len(ordering['elisionCounts']) == 384
    for row in ordering['elisionCounts']:
        assert row['enabled'] == row['default']
        traces = []
        for mode in ordering['modes']:
            text = (paths['ordering'].parent/(row['case']+'-'+mode+'.log')).read_text()
            traces.append(next(line for line in text.splitlines() if line.startswith('emptyPumpTrace=')))
        assert len(set(traces)) == 1
    assert len(commands['ordering']) == 1156
    assert negative['control'] == 'drop-stop-wake' and negative['negativeControls'] == 4 and len(negative['cases']) == 2
    private = paths['negative'].parent/'private-scheduler.cpp'
    assert sha(private) == negative['mutation']['sha256']
    original = (ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp').read_text()
    anchor = 'if(requested)try{wakeForInput();}catch(...){}return requested;'
    assert original.count(anchor) == 1
    assert private.read_text() == original.replace(anchor, 'return requested; /* deliberate missing owner wake */')
    assert 'm_skipEmptyPump=!emptyPump || std::string_view(emptyPump)=="1";' in original
    assert benchmark['smoke'] and benchmark['nativeClosureVerified']
    assert benchmark['coreEpochSha256'] == sha(paths['core'])
    for row in benchmark['rows']:
        assert row['passed'] and row['interrupts']*1000000000 == row['irqHz']*row['measuredVirtualNs']
    for path in benchmark['inputs']:
        if path.endswith('report.json'):
            value = json.loads(Path(path).read_text())
            if 'sourceHashes' in value:
                verify_native(value)
                assert value['providerSha256'] == benchmark['providerSha256']
    assert pairs['sameBinary'] and pairs['selectionExplicit'] and pairs['rounds'] == 14
    assert len(pairs['rows']) == 84 and len(pairs['commands']) == 86 and len(pairs['diagnostics']) == 2
    assert pairs['inputs'][str(paths['benchmark'])] == sha(paths['benchmark'])
    assert pairs['inputs'][str(paths['ordering'])] == sha(paths['ordering'])
    assert pairs['inputs'][str(paths['negative'])] == sha(paths['negative'])
    summary = {}
    for rate in (1000, 10000, 100000):
        rows = [row for row in pairs['rows'] if row['irqHz'] == rate]
        assert len(rows) == 28
        values = {}
        for mode in ('0', '1'):
            selected = [row for row in rows if row['mode'] == mode]
            assert len(selected) == 14
            for row in selected:
                assert row['passed'] and row['affinityRestored'] and not row['profileEnabled']
                assert row['interrupts']*1000000000 == rate*row['measuredVirtualNs'] and row['requestedFactor'] == 0
                log = paths['pairs'].parent/(row['name']+'.log')
                observed = json.loads(next(line.split('=', 1)[1] for line in log.read_text().splitlines() if line.startswith('checkedIrqBench=')))
                assert all(row[key] == value for key, value in observed.items())
            factors = [row['achievedFactor'] for row in selected]
            assert statistics.median(factors) == pairs['medians'][str(rate)][mode]
            values[mode] = dict(median=statistics.median(factors), minimum=min(factors), maximum=max(factors), samples=factors)
        ratios = []
        for index in range(14):
            before = next(row for row in rows if row['name'] == f'{index}-{rate}-0')
            after = next(row for row in rows if row['name'] == f'{index}-{rate}-1')
            ratios.append(after['achievedFactor']/before['achievedFactor'])
        summary[str(rate)] = dict(disabled=values['0'], enabled=values['1'], ratioOfMedians=values['1']['median']/values['0']['median'],
            fasterPairs=sum(ratio > 1 for ratio in ratios), pairRatios=ratios)
    off, on = pairs['diagnostics']
    assert off['profileEnabled'] and on['profileEnabled'] and on['events'] < off['events']
    # The earlier 21-run baseline is a historical reference. Its accepted
    # source closure is checked against its own saved snapshots, never the
    # changed current constructor. It is not used for the paired gain.
    assert len(baseline['rows']) == 21 and not baseline['smoke']
    old_path = next(Path(path) for path in baseline['inputs'] if sha(path) == baseline['coreEpochSha256'])
    old = json.loads(old_path.read_text())
    prior_folder = ROOT/'docs/auditoria/execucao/r04-host-exit'
    prior_manifest = json.loads((prior_folder/'manifesto.json').read_text())
    prior_archive = prior_folder/'evidencia-texto.zip'
    assert sha(prior_archive) == prior_manifest['files']['evidencia-texto.zip']
    assert sha(old_path) == prior_manifest['files']['core-report.json']
    frozen = []
    for path, digest in old['inputs'].items():
        file = Path(path)
        if sha(file) != digest:
            name = 'source/'+file.relative_to(ROOT).as_posix()
            with ZipFile(prior_archive) as archive:
                raw = archive.read(name)
            assert hashlib.sha256(raw).hexdigest() == digest, name
            frozen.append((name, raw))
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    entries = []
    with ZipFile(out/'evidencia-texto.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        def add_bytes(raw, name, source, accepted):
            raw.decode('utf-8'); assert b'\0' not in raw, source
            archive.writestr(name, raw)
            entries.append(dict(path=name, source=str(source), sha256=hashlib.sha256(raw).hexdigest(), bytes=len(raw), accepted=accepted))
        def add(path, name, accepted):
            add_bytes(path.read_bytes(), name, path, accepted)
        for name, raw in frozen:
            add_bytes(raw, 'baseline-frozen/'+name, str(prior_archive)+'!'+name, False)
        for name, source in paths.items():
            (out/(name+'-report.json')).write_bytes(source.read_bytes())
            for path in sorted(source.parent.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log', '.rsp', '.txt', '.ld'):
                    add(path, name+'/'+path.name, name != 'baseline')
            if name == 'core':
                for path in sorted((source.parent/'own-sources').rglob('*.txt')):
                    add(path, 'core/'+path.relative_to(source.parent).as_posix(), True)
        for name in ('core/src/mcu/lqemu/CheckedCpuScheduler.cpp', 'engine/tests/core_empty_pump.cpp',
                'engine/integration/qemu-static/test_empty_pump_ordering.py', 'engine/integration/qemu-static/benchmark_checked_irq.py',
                'engine/integration/qemu-static/benchmark_empty_pump.py', 'engine/integration/qemu-static/publish_empty_pump_default.py'):
            add(ROOT/name, 'source/'+name, True)
    save(out/'archive-index.json', entries)
    files = {path.name: sha(path) for path in sorted(out.iterdir()) if path.is_file()}
    save(out/'manifesto.json', dict(passed=True, campaigns={name: str(path) for name, path in paths.items()},
        publisherSha256=sha(__file__), defaultEnabled=True, exclusiveContinuousOnly=True, serviceCohortsChanged=False,
        defaultAndEnabledCountersIdentical=True, observerStopCases=384, observerStopProcesses=1152, negativeControls=4,
        xtensaProcesses=168, coreRegressionProcesses=280, pairedMeasurements=84, pairsPerRate=14,
        diagnostics=dict(disabled=off, enabled=on), statistics=summary, earlierBaselineMedians=baseline['medianFactors'],
        historicalRegressionResolved=False, globalSpeedAcceptance=False, fullAuditComplete=False, files=files))
    print(json.dumps(dict(passed=True, output=str(out), archiveEntries=len(entries), statistics=summary)))


if __name__ == '__main__':
    main()
