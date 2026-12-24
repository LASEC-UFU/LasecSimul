"""Publish verified builtin SAM factory, ordinary IPC and real TS client evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('report', 'native', 'sdk', 'baseline', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    path = args.report.resolve(); report = json.loads(path.read_text(encoding='utf-8'))
    native = json.loads(args.native.read_text(encoding='utf-8')); verify_native(native)
    sdk = json.loads(args.sdk.read_text(encoding='utf-8'))
    baseline = json.loads(args.baseline.read_text(encoding='utf-8'))
    assert sha(args.baseline) == report['protected'][str(args.baseline.resolve())] and baseline['passed']
    avr_references = [row for row in baseline['commands'] if Path(row['command'][0]).name == 'checked_avr_ipc_test.exe']
    assert len(avr_references) == 16
    for row in avr_references:
        for filename in row['command'][1:4]:
            assert sha(filename) == baseline['inputs'][filename], filename
    assert report['passed'] and not report['smoke'] and sdk['passed'] and sdk['processes'] == 52
    assert report['providerSha256'] == native['providerSha256'] == sdk['providerSha256']
    assert report['sdkFirmwareSha256'] == sha(sdk['elf'])
    assert report['ipcProcesses'] == 14 and report['ipcEpochs'] == 42
    assert report['sdkRegressionProcesses'] == 52 and report['avrRegressionProcesses'] == 16
    assert report['liveTypeScriptEpochs'] == 3 and not report['fullAuditComplete']
    for group in ('inputs', 'protected', 'artifacts', 'generated', 'tools'):
        for filename, digest in report[group].items():
            assert sha(filename) == digest, filename
    for filename, delta in report['sourceDelta'].items():
        assert sha(filename) == delta['current'] and delta['previous'] != delta['current']
    assert len(report['sourceDelta']) == 4
    ipc = [row for row in report['runs'] if row['kind'] == 'ipc']
    assert {(row['factor'], row['idle']) for row in ipc} == {
        (factor, idle) for factor in ('1', '1.5', '2', '2.5', '3', '0', 'switch') for idle in ('0', '1')}
    assert len(report['runs']) == 82
    commands = {row['name']: row for row in report['commands']}
    for row in report['commands']:
        assert not row['returncode'] and sha(path.parent/row['log']) == row['logSha256']
    for row in report['runs']:
        assert row['passed'] and sha(path.parent/row['log']) == row['logSha256']
        text = (path.parent/row['log']).read_text(encoding='utf-8')
        assert 'shutdown failed' not in text and 'quarantined' not in text
        if row['kind'] == 'ipc':
            assert text.count('SAM IPC EPOCH ') == 3 and 'feedback=electrical' in text
        elif row['kind'] == 'sdk-regression':
            assert row['traceEqual']
            original = next(c for c in sdk['commands'] if c['name'] == row['name'][4:])
            reference = args.sdk.resolve().parent/original['log']
            assert sha(reference) == original['logSha256']
            extract = lambda value: '\n'.join(line for line in value.splitlines() if line.startswith(('SDK TRACE ', 'SDK STATE ')))
            assert extract(text) == extract(reference.read_text(encoding='utf-8'))
        else:
            assert row['kind'] == 'avr-regression' and 'epochs=2' in text and 'dll=unloaded' in text
            reference = avr_references[int(row['name'].rsplit('-', 1)[1])]
            assert commands[row['name']]['command'][1:] == reference['command'][1:]
    live = path.parent/commands['sdk-live']['log']
    assert 'SAM SDK LIVE passed=1 epochs=3 profile=sam3x-pio-clock SDK=upstream IRQ=external rates=1,3,0' in live.read_text(encoding='utf-8')
    payload = {}

    def add(name, source):
        data = Path(source).read_bytes(); data.decode('utf-8')
        assert b'\0' not in data and name not in payload, name
        payload[name] = data

    add('reports/ipc.json', path); add('reports/native-reference.json', args.native)
    add('reports/sdk-reference.json', args.sdk)
    add('reports/avr-reference.json', args.baseline)
    for row in report['commands']:
        add('logs/'+row['log'], path.parent/row['log'])
    escaped_sources = []
    for filename in report['inputs']:
        source = Path(filename)
        if source.is_relative_to(ROOT) and source.suffix.lower() in (
                '.c', '.cpp', '.h', '.hpp', '.py', '.xml', '.txt', '.cmake', '.s', '.ts', '.json'):
            relative = source.relative_to(ROOT).as_posix(); data = source.read_bytes()
            if b'\0' in data:
                # Existing TS source contains a literal NUL separator. Keep it
                # reconstructible in a JSON string instead of a binary entry.
                entry = 'source-escaped/'+relative+'.json'
                payload[entry] = (json.dumps(dict(path=relative, sha256=sha(source),
                    encoding='utf-8', text=data.decode('utf-8')), ensure_ascii=True, indent=2)+'\n').encode('utf-8')
                escaped_sources.append(dict(path=relative, entry=entry, sha256=sha(source)))
            else:
                add('source/'+relative, source)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(), __file__)
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    archive = out/'evidencia-texto.zip'
    with ZipFile(archive, 'w', ZIP_DEFLATED) as zipfile:
        for name, data in sorted(payload.items()):
            zipfile.writestr(name, data)
    save(out/'manifesto.json', dict(passed=True,
        scope='Builtin SAM3X factory and ordinary Core IPC, pinned SDK reset and real TypeScript CoreClient; not UI or full Arduino',
        report=dict(path=str(path), sha256=sha(path)), archive=archive.name, archiveSha256=sha(archive), textEntries=len(payload),
        nativeProviderSha256=native['providerSha256'], nativeProviderReused=True, sdkFirmwareReused=True,
        ipcProcesses=14, ipcEpochs=42, sdkRegressionProcesses=52, sdkRegressionEpochs=104,
        avrRegressionProcesses=16, avrRegressionEpochs=32, liveTypeScriptProcesses=1, liveTypeScriptEpochs=3,
        commonObjects=report['commonObjects'], unchangedCommonObjects=report['unchangedCommonObjects'],
        sdkSourcesBundled=False, binaryPayloads=False, escapedOwnSources=escaped_sources,
        uiPaletteAccepted=False, projectSamPersistenceAccepted=False,
        fullArduinoAcceptance=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(payload), output=str(out))))


if __name__ == '__main__':
    main()
