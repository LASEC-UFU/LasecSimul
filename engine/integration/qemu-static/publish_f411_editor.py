# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify and publish text-only evidence for the finite F411 editor profile."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('campaign', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args(); campaign = args.campaign.resolve()
    read = lambda name: json.loads((campaign/name).read_text(encoding='utf-8'))
    tests = read('final-tests-report.json'); core = read('core-v4/report.json')
    browser = read('browser-final/report.json'); avr = read('current-provider-regressions.json')
    assert all(report['passed'] for report in (tests, core, browser, avr))
    assert tests['executionEpochs'] == 14 and not tests['throughputMeasured'] and not tests['fullAuditComplete']
    assert core['realApplicationEntrypoint'] and not core['cleanBuild']
    assert core['compiledFactoryUnits'] == core['compiledAdapterUnits'] == 1 and core['reusedMainObjects'] == 85
    for report in (tests, core):
        for group in ('inputs', 'protected', 'artifacts'):
            for file, digest in report.get(group, {}).items():
                assert sha(file) == digest, file
    for source in ('CheckedMcuFactory.cpp', 'CheckedStm32GpioAdapter.cpp'):
        assert (campaign/'core-v4'/source).read_bytes() == (ROOT/'core/src/mcu/lqemu'/source).read_bytes()
    assert browser['pins'] == 36 and not browser['labelsOverlap'] and not browser['unknownPlaceholder']
    assert browser['firmwareMenu'] and browser['paletteActionForwarded'] and browser['iconsLoaded']
    assert browser['vscodeSurfaceMocked'] and not browser['uartMonitor']
    for group in ('inputs', 'artifacts'):
        for file, digest in browser[group].items():
            assert sha(file) == digest
    assert sha(avr['provider']) == avr['providerSha256'] and sha(avr['referenceReport']) == avr['referenceReportSha256']
    commands = tests['commands']; assert len(commands) == 13
    editor = {row['name']: row for row in commands if row['name'].startswith('final-editor-')}
    assert set(editor) == {'final-editor-'+rate for rate in ('0', '1', '1.5', '2', '2.5', '3', 'switch')}
    for row in editor.values():
        body = Path(row['log']).read_text(encoding='utf-8')
        assert 'F411 EDITOR passed=1 epochs=2' in body and 'GPIO=8 shutdown=clean' in body
        assert 'descriptors=bound firmwareChanges=refused' in body
        assert 'shutdown failed' not in body and 'quarantined' not in body
    regressions = read('regression-commands.json'); baseline = read('baseline-avr32-command.json')
    assert [row['returncode'] for row in regressions] == [0, 0, 1]
    assert baseline['returncode'] == 1
    for file in ('baseline-avr32.log', 'regression-atmega32u4-0.log'):
        assert 'checked MCU startup failed: -28' in (campaign/file).read_text(encoding='utf-8')
    for row in commands + avr['commands'] + regressions:
        assert sha(row['log']) == row['logSha256']
    assert all(row['returncode'] == 0 for row in commands + avr['commands'])
    for row in core['commands']:
        assert row['returncode'] == 0 and sha(campaign/'core-v4'/row['log']) == row['logSha256']
    assert sha(campaign/'baseline-avr32.log') == baseline['logSha256']
    payload = {}

    def add(name, file):
        data = Path(file).read_bytes(); data.decode('utf-8')
        assert b'\0' not in data and name not in payload, name
        payload[name] = data

    for name in ('final-tests-report.json', 'final-test-commands-v1.json', 'final-test-commands.json',
                 'current-provider-regressions.json', 'regression-commands.json', 'baseline-avr32-command.json',
                 'core-v4/report.json', 'core-v4/commands.json', 'core-v4/factory-selection.json',
                 'browser-final/report.json', 'run-final-tests-executed-v1.py', 'run-final-tests-v2.py'):
        add('reports/'+name, campaign/name)
    logs = {Path(row['log']) for row in commands + avr['commands'] + regressions}
    logs.update((campaign/'baseline-avr32.log', campaign/'final-ProjectSerializer.test.log'))
    for file in logs:
        add('logs/'+file.name, file)
    for rate in tests['rates']:
        add('states/'+rate+'.json', campaign/('final-state-'+rate+'.json'))
    sources = json.loads((campaign/'changed-tracked.json').read_text()) + [
        'core/src/mcu/lqemu/CheckedStm32GpioAdapter.cpp',
        'extension/test/e2e/checked-sam3x-browser.cjs',
        'extension/src/mcu/checkedF411Editor.realCore.test.ts',
        'engine/tests/fixtures/st_f411_editor.S',
        'engine/integration/qemu-static/build_f411_editor_core.py',
        'engine/integration/qemu-static/publish_f411_editor.py']
    for source in sources:
        add('source/'+source, ROOT/source)
    output = args.output.resolve(); output.mkdir(parents=True, exist_ok=False)
    archive = output/'evidencia-texto.zip'
    with ZipFile(archive, 'w', ZIP_DEFLATED) as stream:
        for name, data in sorted(payload.items()):
            stream.writestr(name, data)
    save(output/'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive),
        textEntries=len(payload), scope='Experimental STM32F411CE editor, portable project, descriptor binding and logical Stop/Start',
        executionEpochs=14, gpioTransitions=56, requestedRates=tests['rates'], unitSuites=5,
        browserScenarios=1, vscodeSurfaceMocked=True, compiledCppUnits=2, reusedMainObjects=85,
        nativeProviderSha256=next(digest for file, digest in tests['inputs'].items() if Path(file).name=='lqemu-cpu-arm.dll'),
        samRegressionEpochs=2, currentAvrRegressionEpochs=4,
        historicalAvrProviderRefusedByBothMains=True, binariesPublished=False, pcLogsPublished=False,
        throughputMeasured=False, fullBoardAccepted=False, fullNativeRestartUnloadAccepted=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(payload), archiveSha256=sha(archive))))


if __name__ == '__main__':
    main()
