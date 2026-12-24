"""Verify M3/Core, two-model service and M4/loader regressions; text archive only.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('build', 'native', 'loader', 'session', 'scheduler', 'cohort', 'core', 'hal')
    for name in (*names, 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--diagnostic', type=Path, action='append', default=[])
    args = parser.parse_args()
    paths = {name: getattr(args, name).resolve() for name in names}
    reports = {name: json.loads(path.read_text()) for name, path in paths.items()}
    for name, report in reports.items():
        assert report['passed'], name
        for group in ('inputs', 'protected', 'artifacts', 'external', 'generated', 'tools', 'hostExecutables'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, group, path)
        if name != 'native':
            for row in report.get('commands', []):
                assert row['returncode'] == row.get('expected', 0), (name, row)
                log = paths[name].parent/row.get('log', row.get('name', '')+'.log')
                assert log.exists(), log
                assert sha(log) == row['logSha256'], log
    build, native, loader, session, scheduler, cohort, core, hal = (reports[name] for name in names)
    assert build['full'] and not build['nativeObjectReuse'] and len(build['runs']) == 20
    assert native['sourceUnits'] == 916
    verify_native(native)
    packet = paths['native'].parent.parent/'packet'
    assert sha(packet/'recipe.json') == native['recipeSha256']
    assert build['providerSha256'] == native['providerSha256']
    epoch = paths['build'].parent/'epoch.json'
    assert sha(epoch) == build['epochSha256']
    for path, digest in json.loads(epoch.read_text())['inputs'].items():
        assert sha(path) == digest, path
    for row in build['runs']:
        assert row['passed'] and not row['returncode']
        assert sha(paths['build'].parent/row['log']) == row['logSha256']
    assert loader['casesPerCompiler'] == 87 and len(loader['nativeCases']) == 4 and len(loader['planParity']) == 4
    assert session['processes'] == len(session['rows']) == 48 and session['firmwareEpochs'] == 96
    assert not session['partialProvider'] and session['coreModel'] == 'cortex-m3' and session['cpuidPart'] == 'c23'
    assert not session['fpu'] and session['irqLines'] == 45 and session['priorityBits'] == 4
    assert not session['snapshotSupported']
    session_grid = {(compiler, hz, image, mode, owner) for compiler in ('gcc', 'msvc') for hz in (4000000, 12000000, 84000000)
        for image in ('elf', 'bin') for mode in ('exclusive', 'service') for owner in ('main', 'worker')}
    assert {(r['compiler'], r['hz'], r['image'], r['mode'], r['owner']) for r in session['rows']} == session_grid
    for row in session['rows']:
        log = paths['session'].parent/row['log']; assert sha(log) == row['logSha256']
        text = log.read_text()
        assert text.count('maps=retired') == row['epochs']
        assert 'profileRefusals=4 terminalClosed=1' in text and 'quarantined' not in text
    assert not scheduler['smoke'] and scheduler['binariesReused'] and len(scheduler['rows']) == scheduler['processes'] == 288
    scheduler_grid = {(compiler, hz, factor, origin, image, idle) for compiler in ('gcc', 'msvc') for hz in (4000000, 12000000, 84000000)
        for factor in ('1', '1.5', '2', '2.5', '3', '0') for origin in (0, 123456789) for image in ('elf', 'bin') for idle in ('0', '1')}
    assert {(r['compiler'], r['hz'], r['factor'], r['origin'], r['image'], r['idle']) for r in scheduler['rows']} == scheduler_grid
    for row in scheduler['rows']:
        log = paths['scheduler'].parent/row['log']; assert sha(log) == row['logSha256']
        text = log.read_text()
        assert 'irq=44 systick=15 maps=retired trace=' in text and 'quarantined' not in text
        assert text.split(' trace=')[-1].strip() == row['trace'] == scheduler['traces'][str(row['hz'])]
    assert cohort['processes'] == len(cohort['rows']) == 18 and cohort['logicalSessions'] == 1170
    assert cohort['fixedCommonClockHz'] == 4000000 and cohort['ownOracleReused']
    assert {(row['compiler'], tuple(row['models']), row['mode']) for row in cohort['rows']} == {
        (compiler, models, mode) for compiler in ('gcc', 'msvc') for models in (('cortex-m3', 'cortex-m3'),
            ('cortex-m4f', 'cortex-m3'), ('cortex-m3', 'cortex-m4f')) for mode in ('normal', 'frontier', 'throw')}
    for row in cohort['rows']:
        log = paths['cohort'].parent/row['log']; assert sha(log) == row['logSha256']
        text = log.read_text()
        assert 'CORE_SERVICE sessions=65 cores=2 reusable=1 mappingsReleased=1' in text
        assert 'SERVICE_TIME rational=1 samples=258 generationChecked=64 outputPreserved=1 ownerRefused=1 readOnly=1' in text
        assert 'quarantined' not in text and 'shutdown failed' not in text
    assert len(core['runs']) == 168 and core['regressionProcesses'] == 280
    assert core['unchangedCommonObjects'] == 79
    for row in core['runs']:
        assert row['passed'] and sha(paths['core'].parent/row['log']) == row['logSha256']
    assert len(hal['cases']) == 67 and hal['nativeClosureVerified'] and hal['baselineTracesEqual']
    for row in hal['cases']:
        assert not row['returncode'] and row['baselineTraceEqual']
        assert sha(paths['hal'].parent/row['log']) == row['logSha256']
    for name in ('session', 'scheduler', 'cohort', 'hal'):
        assert reports[name]['providerSha256'] == native['providerSha256'], name
    for name in ('session', 'scheduler', 'cohort'):
        assert reports[name]['inputs'][str(paths['native'])] == sha(paths['native'])
    assert scheduler['inputs'][str(paths['session'])] == sha(paths['session'])
    assert cohort['inputs'][str(paths['session'])] == sha(paths['session'])
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    entries = []
    with ZipFile(out/'evidencia-texto.zip', 'w', ZIP_DEFLATED, compresslevel=9) as archive:
        def add(path, name, accepted):
            raw = path.read_bytes(); raw.decode('utf-8'); assert b'\0' not in raw, path
            archive.writestr(name, raw)
            entries.append(dict(path=name, source=str(path), sha256=hashlib.sha256(raw).hexdigest(), bytes=len(raw), accepted=accepted))
        for name, source in paths.items():
            if name != 'native':
                (out/(name+'-report.json')).write_bytes(source.read_bytes())
            for path in sorted(source.parent.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log', '.rsp', '.txt', '.ld', '.xml'):
                    add(path, name+'/'+path.name, True)
            for path in sorted(reports[name].get('generated', {})):
                file = Path(path)
                if file.parent != source.parent and file.suffix in ('.c', '.cpp', '.h', '.xml', '.txt', '.ld'):
                    add(file, name+'/generated/'+file.relative_to(source.parent).as_posix(), True)
            for path in sorted((source.parent/'own-sources').rglob('*.txt')):
                add(path, name+'/'+path.relative_to(source.parent).as_posix(), True)
            if name == 'native':
                for path in sorted((source.parent/'logs').glob('*.log')):
                    add(path, 'native/logs/'+path.name, True)
        for folder in args.diagnostic:
            for path in sorted(folder.iterdir()):
                if path.is_file() and path.suffix in ('.json', '.log'):
                    add(path, 'diagnostic/'+folder.name+'/'+path.name, False)
        for name in ('recipe.json', 'recipe.sha256', 'replay.py'):
            add(packet/name, 'native/packet/'+name, True)
        sources = ['engine/cpu/tcg/arm_core.c', 'engine/cpu/tcg/arm_core_chip.c', 'engine/cpu/tcg/arm_core_chip.h',
            'engine/cpu/tcg/arm_engine.c', 'engine/cpu/tcg/arm_instance.c', 'engine/chips/sam3x8e-core.xml',
            'core/src/mcu/lqemu/CheckedFirmwareLoader.cpp', 'engine/tests/fixtures/sam3x_core.S',
            'core/test/core/mcu/CheckedSam3xSessionTest.cpp', 'core/test/core/mcu/CheckedSam3xSchedulerTest.cpp',
            'engine/integration/qemu-static/test_service_api.py', 'engine/integration/qemu-static/test_sam3x_session.py',
            'engine/integration/qemu-static/test_sam3x_scheduler.py', 'engine/integration/qemu-static/test_sam3x_cohort.py',
            'engine/integration/qemu-static/replay_checked_hal.py', 'engine/integration/qemu-static/publish_sam3x_core.py']
        for name in sources:
            add(ROOT/name, 'source/'+name, True)
    save(out/'archive-index.json', entries)
    files = {path.name: sha(path) for path in sorted(out.iterdir()) if path.is_file()}
    save(out/'manifesto.json', dict(passed=True, campaigns={name: str(path) for name, path in paths.items()},
        publisherSha256=sha(__file__), nativeReportSha256=sha(paths['native']), nativeProviderSha256=native['providerSha256'],
        nativeSourceUnits=916, nativeObjectReuse=False, m4NativeRegressionProcesses=20, loaderCasesPerCompiler=87,
        m3SessionProcesses=48, m3FirmwareEpochs=96, profileRefusals=192, m3SchedulerProcesses=288,
        sameAndMixedModelCohortProcesses=18, cohortLogicalSessions=1170, m4HalCasesOnNewProvider=67,
        xtensaProcesses=168, coreRegressionProcesses=280, coreRegressionUsesExistingAcceptedArmProvider=True,
        m3SchedulerTraceSha256={hz: hashlib.sha256(trace.encode()).hexdigest() for hz, trace in scheduler['traces'].items()},
        cpuidPart='c23', fpu=False, irqLines=45, priorityBits=4, m3SnapshotSupported=False,
        samPeripheralAcceptance=False, arduinoDueAcceptance=False, nativeRuntimeRestart=False,
        performanceAcceptance=False, fullAuditComplete=False, files=files))
    print(json.dumps(dict(passed=True, output=str(out), archiveEntries=len(entries))))


if __name__ == '__main__':
    main()
