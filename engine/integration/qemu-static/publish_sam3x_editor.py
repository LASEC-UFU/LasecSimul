"""Verify and publish SAM editor lifecycle, AVR compatibility and actual browser evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('report', 'core', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    path = args.report.resolve();report = json.loads(path.read_text(encoding='utf-8'))
    core = json.loads(args.core.read_text(encoding='utf-8'))
    assert report['passed'] and not report['smoke'] and core['passed']
    assert report['coreHostReused'] and report['noCppCompilation'] and not report['fullAuditComplete']
    assert sha(args.core) == report['protected'][str(args.core.resolve())]
    assert report['providerSha256'] == core['providerSha256'] and report['firmwareSha256'] == core['sdkFirmwareSha256']
    assert report['samProcesses'] == report['avrProcesses'] == 14 and len(report['runs']) == 28
    factors = ('1', '1.5', '2', '2.5', '3', '0', 'switch')
    sam = [row for row in report['runs'] if row['kind'] == 'sam']
    assert {(r['factor'], r['idle']) for r in sam} == {(f, i) for f in factors for i in ('0', '1')}
    avr = [row for row in report['runs'] if row['kind'] != 'sam']
    assert {(r['kind'], r['factor']) for r in avr} == {(m, f) for m in ('atmega328p', 'atmega32u4') for f in factors}
    for group in ('inputs', 'protected', 'tools', 'artifacts'):
        for filename, digest in report[group].items():
            assert sha(filename) == digest, filename
    for filename, delta in report['sourceDelta'].items():
        assert sha(filename) == delta['current'] and Path(filename).is_relative_to(ROOT/'extension')
    commands = {row['name']: row for row in report['commands']}
    for row in report['commands']:
        assert row['returncode'] == 0 and sha(path.parent/row['log']) == row['logSha256']
    assert all(name in commands for name in ('typescript', 'webview', 'unit-CoreClient.test', 'unit-checkedMcuInsertion.test',
        'unit-checkedMcuProject.test', 'unit-ProjectSerializer.test', 'unit-checkedMcuFirmware.test'))
    for row in report['runs']:
        assert row['passed'] and row['epochs'] == 2
        command = commands[row['name']];text = (path.parent/command['log']).read_text(encoding='utf-8')
        assert 'shutdown failed' not in text and 'quarantined' not in text
        assert 'restart=fresh' in text and 'cache=per-execution' in text and 'changes=refused' in text and 'shutdown=clean' in text
    assert set(report['browserReports']) == {'sam', 'atmega328p', 'atmega32u4'}
    for model, browser in report['browserReports'].items():
        assert browser['passed'] and browser['firmwareMenu'] and browser['paletteActionForwarded']
        assert not browser['labelsOverlap'] and not browser['unknownPlaceholder'] and browser['vscodeSurfaceMocked']
        assert browser['vscodeThemeMocked'] and browser['iconsLoaded']
        assert browser['pins'] == {'sam': 103, 'atmega328p': 23, 'atmega32u4': 26}[model]
    payload = {}

    def add(name, source):
        data = Path(source).read_bytes();data.decode('utf-8')
        assert b'\0' not in data and name not in payload, name
        payload[name] = data

    add('reports/editor.json', path);add('reports/core-reference.json', args.core)
    for row in report['commands']:
        add('logs/'+row['log'], path.parent/row['log'])
    for model in report['browserReports']:
        add('reports/browser-'+model+'.json', path.parent/('browser-'+model)/'report.json')
    for filename in report['artifacts']:
        source = Path(filename)
        if source.parent == path.parent and source.name.endswith('-state.json'):
            add('states/'+source.name, source)
    escaped = []
    for filename in report['inputs']:
        source = Path(filename)
        assert source.is_relative_to(ROOT), filename
        relative = source.relative_to(ROOT).as_posix();data = source.read_bytes()
        if b'\0' in data:
            entry = 'source-escaped/'+relative+'.json'
            payload[entry] = (json.dumps(dict(path=relative, sha256=sha(source), encoding='utf-8', text=data.decode('utf-8')),
                ensure_ascii=True, indent=2)+'\n').encode('utf-8')
            escaped.append(dict(path=relative, entry=entry, sha256=sha(source)))
        else:
            add('source/'+relative, source)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(), __file__)
    out = args.output.resolve();out.mkdir(parents=True, exist_ok=False)
    archive = out/'evidencia-texto.zip'
    with ZipFile(archive, 'w', ZIP_DEFLATED) as zipfile:
        for name, data in sorted(payload.items()):
            zipfile.writestr(name, data)
    save(out/'manifesto.json', dict(passed=True,
        scope='Experimental SAM3X insertion, portable project, explicit firmware and logical Stop/Start with real Core; actual schematic/palette bundles and AVR compatibility',
        report=dict(path=str(path), sha256=sha(path)), archive=archive.name, archiveSha256=sha(archive), textEntries=len(payload),
        coreHostReused=True, nativeProviderSha256=core['providerSha256'], nativeProviderReused=True, sdkElfReused=True,
        samProcesses=14, samEpochs=28, avrProcesses=14, avrEpochs=28, browserScenarios=3, unitSuites=5,
        cppCompilationJobs=0, sdkSourcesBundled=False, binaryPayloads=False, escapedOwnSources=escaped,
        experimentalEditorAccepted=True, portableRootProjectAccepted=True, logicalStopStartAccepted=True,
        vscodeSurfaceMocked=True, physicalDueBoardAccepted=False, fullArduinoAcceptance=False,
        fullNativeRestartUnloadAccepted=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(payload), output=str(out))))


if __name__ == '__main__':
    main()
