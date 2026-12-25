"""Publish text-only evidence for the guarded one-core service elision.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import subprocess
import zipfile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--campaign', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--regression-phase', default='regressions-final3')
    a = p.parse_args()
    root, out = a.campaign.resolve(), a.output.resolve()
    assert Path(a.regression_phase).name == a.regression_phase and a.regression_phase.startswith('regressions')
    assert not out.exists()
    reports = {name: json.loads((root/name/'report.json').read_text(encoding='utf-8')) for name in
        ('ordering', 'negative', 'smoke-clock-fixed', 'benchmark', a.regression_phase)}
    assert all(r['passed'] for r in reports.values())
    order, negative, bench, regression = (reports[n] for n in ('ordering', 'negative', 'benchmark', a.regression_phase))
    assert len(order['cases']) == 960 and not order['mismatches'] and order['backends'] == 'both'
    assert negative['negativeControls'] == 8 and negative['control'] == 'drop-stop-wake'
    assert not bench['smoke'] and bench['comparison'] == 'service-empty-pump'
    assert len(bench['rows']) == 56 and len(bench['diagnostics']) == 4
    assert len(regression['commands']) == 210 and len(regression['rows']) == 70
    payload, transcoded, own_inputs = {}, [], {}
    tracked = set(subprocess.check_output(['git', 'ls-files'], cwd=ROOT, text=True).splitlines())
    tracked.update(('engine/integration/qemu-static/verify_service_empty_pump_regressions.py',
        'engine/integration/qemu-static/publish_service_empty_pump.py'))
    text_extensions = {'.c', '.cpp', '.h', '.hpp', '.inc', '.py', '.md', '.txt', '.json', '.xml', '.xsd', '.cmake', '.def', '.st'}

    def add(name, path, digest=None):
        path = Path(path)
        raw = path.read_bytes()
        if digest:
            assert sha(path) == digest, path
        try:
            raw.decode('utf-8')
        except UnicodeDecodeError:
            assert name.endswith('.log'), name
            transcoded.append(dict(entry=name, encoding='cp1252', originalSha256=sha(path)))
            raw = raw.decode('cp1252').encode('utf-8')
        assert b'\0' not in raw, name
        if name in payload:
            assert payload[name] == raw, name
        payload[name] = raw

    for phase, report in reports.items():
        directory = root/phase
        for group in ('inputs', 'protected', 'artifacts'):
            for name, digest in report.get(group, {}).items():
                path = Path(name)
                if sha(path) != digest:
                    assert path == ROOT/'core/test/core/mcu/CheckedCpuServiceSchedulerTest.cpp', path
                    snapshot = root/'benchmark/source'/path.relative_to(ROOT)
                    assert sha(snapshot) == digest, snapshot
                    add('history/'+phase+'/source/'+path.relative_to(ROOT).as_posix(), snapshot, digest)
                    continue
                if not path.is_relative_to(ROOT):
                    continue
                relative = path.relative_to(ROOT).as_posix()
                if relative in tracked and (path.suffix in text_extensions or not path.suffix):
                    own_inputs[relative] = digest
        for path in directory.iterdir():
            if path.is_file() and path.suffix in ('.json', '.log'):
                add('campaign/'+phase+'/'+path.name, path)
        commands = report.get('commands') or json.loads((directory/'commands.json').read_text())
        for row in commands:
            log = directory/row.get('log', row['name']+'.log')
            assert sha(log) == row['logSha256'], log
        for row in report.get('buildCommands', []):
            assert sha(directory/row['log']) == row['logSha256']
        for name in ('runner.py.txt', 'core_empty_pump.cpp.txt', 'runner.py', 'private-scheduler.cpp.txt', 'private-scheduler.cpp'):
            path = directory/name
            if path.exists():
                add('campaign/'+phase+'/executed-source/'+name, path)
    for path in (root/'benchmark/source').rglob('*'):
        if path.is_file():
            relative = path.relative_to(root/'benchmark/source').as_posix()
            assert sha(path) == bench['inputs'][str(ROOT/relative)]
            if sha(path) != sha(ROOT/relative):
                assert relative == 'core/test/core/mcu/CheckedCpuServiceSchedulerTest.cpp'
                add('before-core-fixture/'+relative, path)
            else:
                add('source/'+relative, path)
    for relative, digest in own_inputs.items():
        add('source/'+relative, ROOT/relative, digest)
    own = Path(__file__).resolve()
    add('source/'+own.relative_to(ROOT).as_posix(), own)
    for row in bench['sourceDelta']:
        add('before-core/'+Path(row['path']).relative_to(ROOT).as_posix(), row['snapshot'], row['before'])
    for name, row in regression['historicalNativeSources'].items():
        add('before-native/'+Path(name).relative_to(ROOT).as_posix(), row['snapshot'], row['sha256'])
    # The failed smoke is retained under its own source epoch, not accepted.
    failed = root/'smoke'
    for path in failed.iterdir():
        if path.is_file() and path.suffix in ('.json', '.log', '.txt'):
            add('history/clock-fixture-before-reentrancy-fix/'+path.name, path)
    for path in (root/'regressions').rglob('*'):
        if path.is_file() and path.suffix in text_extensions:
            add('history/regressions-before-provider-index-fix/'+path.relative_to(root/'regressions').as_posix(), path)
    for phase in ('regressions-final', 'regressions-final2'):
        for path in (root/phase).rglob('*'):
            if path.is_file() and path.suffix in text_extensions.union({'.log'}):
                add('history/'+phase+'/'+path.relative_to(root/phase).as_posix(), path)
    for directory in root.glob('idle-diagnostic-*'):
        for path in directory.iterdir():
            if path.is_file() and path.suffix in text_extensions.union({'.log'}):
                add('history/'+directory.name+'/'+path.name, path)
    for name in ('diagnostic-late-driver.log', 'diagnostic-late-driver.json',
                 'diagnostic-late-driver-disabled.log', 'diagnostic-late-driver-disabled.json'):
        add('history/duplicate-driver-fixture/'+name, root/name)
    add('campaign/launch.json', root/'launch.json')
    summary = {}
    for compiler in ('gcc', 'msvc'):
        ratios = bench['pairedRatios'][compiler]
        blocks = [{mode: statistics.median(row['achievedFactor'] for row in bench['rows']
            if row['compiler'] == compiler and row['emptyPump'] == mode and lo <= row['pair'] < lo+7)
            for mode in ('0', '1')} for lo in (0, 7)]
        summary[compiler] = dict(medians=bench['medians'][compiler], medianPairedRatio=statistics.median(ratios),
            fasterPairs=sum(v > 1 for v in ratios), ratioRange=[min(ratios), max(ratios)], blocks=blocks)
    out.mkdir(parents=True)
    archive = out/'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, raw in sorted(payload.items()):
            info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, raw)
    with zipfile.ZipFile(archive) as z:
        assert z.testzip() is None and len(z.namelist()) == len(payload)
        for name, raw in payload.items():
            assert z.read(name) == raw
    save(out/'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive), entries=len(payload),
        entrySha256={name: hashlib.sha256(raw).hexdigest() for name, raw in sorted(payload.items())}, transcodedLogs=transcoded,
        reports={name: dict(path=str(root/name/'report.json'), sha256=sha(root/name/'report.json')) for name in reports},
        statistics=summary, observerStopClockScenarios=960, observerStopClockProcesses=2880, negativeControls=8,
        measuredWindows=56, profiledWindows=4, regressionProcesses=210, testsSequential=True, compilerJobs=2,
        oneCoreServiceDefaultEnabled=True, exclusiveDefaultUnchanged=True, serviceCohortElisionEnabled=False,
        nativeProvidersRebuilt=False, coreBuildFresh=False, fullSamCorpusMatrix=False, cohortTestFixtureRelinked=True,
        ownSourceBodiesIncluded=True, ownNativeBridgeSourceBodiesIncluded=True, thirdPartyNativeAndSdkBodiesIncluded=False,
        binariesIncluded=False, privatePcLogsIncluded=False,
        historicalRegressionResolved=False, globalSpeedAcceptance=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(payload), statistics=summary)), flush=True)


if __name__ == '__main__':
    main()
