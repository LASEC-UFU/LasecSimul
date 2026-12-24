#!/usr/bin/env python3
"""Verify and publish text-only evidence for the reusable Xtensa/Core firmware service.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def save(path, value):
    path.write_bytes((json.dumps(value, indent=2, ensure_ascii=False)+'\n').encode())


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('native', 'session', 'legacy_session', 'core', 'projection', 'registry',
             'instance', 'direct', 'rr', 'elf', 'legacy')
    for name in names:
        parser.add_argument('--'+name.replace('_','-'), type=Path, required=True, help='campaign report.json')
    parser.add_argument('--rejected-core', type=Path)
    parser.add_argument('--rejected-native', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    reports = {}
    for name in names:
        source = getattr(args, name).resolve()
        report = json.loads(source.read_text())
        assert report['passed'], name
        for group in ('inputs', 'protected', 'dependencyHashes', 'generated', 'artifacts', 'external'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, group, path)
        for row in report.get('commands', []):
            assert sha(source.parent/row['log']) == row['logSha256'], (name, row['log'])
        for row in report.get('runs', []):
            assert row['passed'], (name, row)
            assert sha(source.parent/row['log']) == row['logSha256'], (name, row['log'])
        for row in report.get('controls', []):
            assert row['detected'], (name, row)
        if 'exe' in report:
            assert sha(report['exe']) == report['exeSha256'], name
        reports[name] = report
    native = reports['native']
    assert native['checkedProvider'] and not native['functionalAcceptance']
    assert native['singleCore'] and native['rationalClockRequired'] and native['rcuConstructorDeferred']
    assert native['modulePinnedOnActivation'] and not native['nativeRuntimeRestart']
    assert sum('-c' in row['command'] for row in native['commands']) == 27
    assert sha(native['provider']) == native['providerSha256']
    for row in native['runtimeDependencies'].values():
        assert sha(row['path']) == row['sha256']
    for name in ('session', 'legacy_session', 'core'):
        assert reports[name]['providerSha256'] == native['providerSha256']
        assert reports[name]['provider'] == native['provider']
    assert len(reports['session']['runs']) == 16
    assert reports['session']['moduleUnloadBeforeActivation']
    assert not reports['session']['moduleUnloadAfterActivation']
    assert len(reports['legacy_session']['runs']) == 16
    assert reports['session']['firmwareEpochs'] == 2112 and reports['session']['reusableFirmwareSessions']
    assert sum(row['epochs']==1000 for row in reports['session']['runs']) == 2
    assert len(reports['core']['runs']) == 48 and reports['core']['regressionProcesses'] == 280
    for row in reports['core']['runs']:
        assert row['referenceTimerYieldUnits'] == 2
        assert (row['outputCycle'], row['readCycle'], row['echoCycle']) == (8, 1011, 1012)
    assert reports['core']['firmwareCircuitEpochs'] == 72
    assert sum(row.get('kind')=='service' and row['epochs']==3 for row in reports['core']['runs']) == 24
    expected = {'instance': (24, 8), 'direct': (24, 6), 'rr': (12, 6), 'elf': (8, 0), 'legacy': (4, 6)}
    for name, (normal, negative) in expected.items():
        assert len(reports[name]['runs']) == normal, name
        assert len(reports[name].get('controls', [])) == negative, name
    assert reports['projection']['outputsIdentical'] == 7
    assert reports['projection']['idempotent'] and reports['projection']['unrecordedEditRefused']
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    entries = []
    with ZipFile(out/'evidencia-texto.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        def add(source, target, accepted):
            raw = source.read_bytes()
            assert b'\0' not in raw, source
            archive.writestr(target, raw)
            entries.append(dict(path=target, source=str(source), sha256=sha(source), bytes=len(raw), accepted=accepted))
        for name in names:
            report = getattr(args, name).resolve()
            (out/(name+'-report.json')).write_bytes(report.read_bytes())
            for source in sorted(report.parent.iterdir()):
                if source.is_file() and source.suffix in ('.json', '.log', '.rsp'):
                    add(source, name+'/'+source.name, True)
        for name in ('rejected_core', 'rejected_native'):
            folder = getattr(args, name)
            if folder:
                assert not (folder/'report.json').exists(), 'diagnostic must not be an accepted campaign'
                for source in sorted(folder.iterdir()):
                    if source.is_file() and source.suffix in ('.json', '.log', '.cpp', '.py'):
                        add(source, 'diagnostic-'+name+'/'+source.name, False)
    save(out/'archive-index.json', entries)
    files = {source.name: sha(source) for source in sorted(out.iterdir()) if source.is_file()}
    save(out/'manifesto.json', dict(
        passed=True, scope='retained Xtensa core0: reusable firmware epochs through Core service and solved circuit; terminal native boot',
        campaigns={name: str(getattr(args, name).resolve()) for name in names},
        analyzer=str(Path(__file__).resolve()), analyzerSha256=sha(__file__),
        sessionProcesses=16, firmwareSessionEpochs=2112, exclusiveSessionRegressionProcesses=16,
        coreCircuitProcesses=48, serviceCircuitProcesses=24, serviceCircuitEpochs=72, coreRegressionProcesses=280,
        nativeRegressionProcesses=72, nativeNegativeControls=26,
        compiledUnits=27, ownCompiledUnits=19, nativeCompiledUnits=8,
        nativeProtectedReferenceFiles=len(native['protected']),
        nativeDiscoveredDependencies=len(native['dependencyHashes']),
        runtimeDependencyDlls=len(native['runtimeDependencies']),
        unchangedCoreCommonObjects=reports['core']['unchangedCommonObjects'],
        fixedFrequency=True, singleCore=True, oneNativeBootPerProcess=True, reusableFirmwareSessions=True,
        moduleUnloadBeforeActivation=True, modulePinnedAfterActivation=True,
        nativeRuntimeRestart=False, moduleUnloadAfterActivation=False,
        espIdfAcceptance=False, physicalCyclesExact=False, performanceAcceptance=False,
        laboratoryGpioOnly=True, files=files))
    print(json.dumps(dict(passed=True, archiveEntries=len(entries), output=str(out))))


if __name__ == '__main__':
    main()
