"""Verify nominal SAM3X PMC/PIO circuit, regressions and HAL; text-only archive.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, NATIVE, sha, save
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('core', 'hal', 'native', 'session', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--diagnostic', type=Path, action='append', default=[])
    args = parser.parse_args()
    paths = {name: getattr(args, name).resolve() for name in ('core', 'hal', 'native', 'session')}
    reports = {name: json.loads(path.read_text(encoding='utf-8')) for name, path in paths.items()}
    for name, report in reports.items():
        assert report['passed'], name
        for group in ('inputs', 'protected', 'artifacts', 'generated'):
            for path, digest in report.get(group, {}).items():
                assert sha(path) == digest, (name, path)
        if name != 'native':
            for row in report['commands']:
                assert row['returncode'] == row.get('expected', 0), row['name']
                assert sha(paths[name].parent/row['log']) == row['logSha256'], row['name']
    core, hal, native = (reports[name] for name in ('core', 'hal', 'native'))
    session = reports['session']
    assert session['processes'] == len(session['rows']) == 48 and session['firmwareEpochs'] == 96
    assert session['providerSha256'] == native['providerSha256']
    for row in session['rows']:
        assert row['passed'] and sha(paths['session'].parent/row['log']) == row['logSha256']
    verify_native(native)
    assert native['sourceUnits'] == 916
    native_root = paths['native'].parent.parent
    build = json.loads((native_root/'report.json').read_text(encoding='utf-8'))
    assert build['passed'] and build['full'] and not build['nativeObjectReuse'] and len(build['runs']) == 20
    assert build['providerSha256'] == native['providerSha256']
    for path, digest in build['hostExecutables'].items():
        assert sha(path) == digest, path
    epoch_path = native_root/'epoch.json'; assert sha(epoch_path) == build['epochSha256']
    for path, digest in json.loads(epoch_path.read_text(encoding='utf-8'))['inputs'].items():
        assert sha(path) == digest, path
    packet = native_root/'packet'; assert sha(packet/'recipe.json') == native['recipeSha256']
    assert core['providerSha256'] == hal['providerSha256'] == native['providerSha256']
    assert not core['smoke'] and core['processes'] == len(core['runs']) == 48 and core['epochs'] == 96
    grid = {(factor, origin, mode, idle) for factor in ('1', '1.5', '2', '2.5', '3', '0')
        for origin in (0, 123456789) for mode in ('exclusive', 'service') for idle in ('0', '1')}
    assert {(r['factor'], r['origin'], r['mode'], r['idle']) for r in core['runs']} == grid
    for row in core['runs']:
        assert row['passed'] and sha(paths['core'].parent/row['log']) == row['logSha256']
    assert core['commonObjects'] == 80 and core['unchangedCommonObjects'] >= 79
    assert core['regressionProcesses'] == len(core['regressions']) == 448 and core['regressionTraceEqual']
    assert all(row['traceEqual'] for row in core['regressions'])
    assert len(hal['cases']) == 67 and hal['baselineTracesEqual'] and hal['nativeClosureVerified']
    assert hal['coreObjectsReused'] == 80
    for row in hal['cases']:
        assert row['baselineTraceEqual'] and not row['returncode']
        assert sha(paths['hal'].parent/row['log']) == row['logSha256']
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    payload = {}

    def add(name, path):
        path = Path(path); data = path.read_bytes()
        data.decode('utf-8')
        assert '\x00' not in data.decode('utf-8') and name not in payload, name
        payload[name] = data

    for name, path in paths.items():
        add('reports/'+name+'.json', path)
        if name != 'native':
            for row in reports[name]['commands']:
                add('logs/'+name+'/'+row['log'], path.parent/row['log'])
    add('reports/native-build.json', native_root/'report.json')
    add('reports/native-epoch.json', epoch_path)
    add('native-recipe/recipe.json', packet/'recipe.json')
    add('native-recipe/replay.py', packet/'replay.py')
    for row in build['runs']:
        assert row['passed'] and not row['returncode'] and sha(native_root/row['log']) == row['logSha256']
        add('logs/native/'+row['log'], native_root/row['log'])
    for path in core['inputs']:
        candidate = Path(path)
        if candidate.is_relative_to(ROOT) and candidate.suffix.lower() in ('.c', '.cpp', '.h', '.hpp', '.py', '.xml', '.txt', '.cmake', '.s'):
            add('source/'+candidate.relative_to(ROOT).as_posix(), candidate)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(), __file__)
    for name in NATIVE:
        assert sha(ROOT/name) == sha(packet/'fs/project'/name), name
        key = 'source/'+name
        if key not in payload:
            add(key, ROOT/name)
    diagnostics = []
    for index, folder in enumerate(args.diagnostic):
        folder = folder.resolve(); commands = folder/'commands.json'
        if not commands.exists():
            continue
        rows = json.loads(commands.read_text(encoding='utf-8'))
        diagnostics.append(dict(directory=str(folder), acceptance=False, commandsSha256=sha(commands)))
        add(f'diagnostics/{index}/commands.json', commands)
        for row in rows:
            log = folder/row['log']; assert sha(log) == row['logSha256']
            add(f'diagnostics/{index}/'+row['log'], log)
    archive = out/'evidencia-texto.zip'
    with ZipFile(archive, 'w', ZIP_DEFLATED) as zipfile:
        for name, data in sorted(payload.items()):
            zipfile.writestr(name, data)
    save(out/'manifesto.json', dict(passed=True, scope='nominal SAM3X PMC/PIO in the real Core; SDK/board acceptance remains open',
        reports={name: dict(path=str(path), sha256=sha(path)) for name, path in paths.items()},
        archive=archive.name, archiveSha256=sha(archive), textEntries=len(payload),
        nativeProviderRebuilt=True, nativeProviderReusedInCore=True, nativeSourceUnits=916, coreProcesses=48, firmwareEpochs=96,
        regressionProcesses=448, halProcesses=67, fixedClockM3Processes=48, fixedClockM3Epochs=96, diagnostics=diagnostics,
        binaryPayloads=False, physicalTimingAcceptance=False, arduinoDueAcceptance=False,
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True, entries=len(payload), output=str(out))))


if __name__ == '__main__':
    main()
