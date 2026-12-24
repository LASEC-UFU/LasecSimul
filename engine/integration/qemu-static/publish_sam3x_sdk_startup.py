"""Verify pinned SDK startup in Core; publish owned sources/logs, no SDK body.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
from test_service_api import ROOT, sha, save
from test_context_retirement import verify as verify_native
from test_sam3x_sdk_startup import SDK_COMMIT


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('report', 'native', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--diagnostic', type=Path, action='append', default=[])
    args = parser.parse_args()
    path = args.report.resolve(); report = json.loads(path.read_text(encoding='utf-8'))
    native = json.loads(args.native.read_text(encoding='utf-8')); verify_native(native)
    assert report['passed'] and not report['smoke'] and report['binariesReused']
    assert report['sdkCommit'] == SDK_COMMIT and report['providerSha256'] == native['providerSha256']
    assert report['processes'] == len(report['runs']) == 52 and report['epochs'] == 104
    grid = {(factor, origin, mode, idle, 'normal') for factor in ('1', '1.5', '2', '2.5', '3', '0')
        for origin in (0, 123456789) for mode in ('exclusive', 'service') for idle in ('0', '1')}
    grid |= {('0', 0, mode, idle, 'skip-reset') for mode in ('exclusive', 'service') for idle in ('0', '1')}
    assert {(r['factor'], r['origin'], r['mode'], r['idle'], r['control']) for r in report['runs']} == grid
    for group in ('inputs', 'protected', 'artifacts', 'generated', 'upstream'):
        for filename, digest in report[group].items():
            assert sha(filename) == digest, filename
    traces = {}
    for row in report['runs']:
        log = path.parent/row['log']; assert row['passed'] and sha(log) == row['logSha256']
        text = log.read_text(encoding='utf-8')
        expected = 'bypassed-detected' if row['control'] == 'skip-reset' else 'upstream'
        assert f"SAM SDK CORE epochs={row['epochs']} reset={expected} RAM=poisoned maps=retired" in text
        assert 'quarantined' not in text and 'shutdown failed' not in text
        trace = '\n'.join(line for line in text.splitlines() if line.startswith(('SDK TRACE ', 'SDK STATE ')))
        key = (row['mode'], row['control'])
        if key in traces:
            assert traces[key] == trace
        traces[key] = trace
    payload = {}

    def add(name, source):
        data = Path(source).read_bytes(); data.decode('utf-8')
        assert b'\0' not in data and name not in payload, name
        payload[name] = data

    add('reports/sdk.json', path); add('reports/native-reference.json', args.native)
    for row in report['commands']:
        assert not row['returncode'] and sha(path.parent/row['log']) == row['logSha256']
        add('logs/'+row['log'], path.parent/row['log'])
    for filename in report['inputs']:
        p = Path(filename)
        if p.is_relative_to(ROOT) and p.suffix.lower() in ('.c', '.cpp', '.h', '.hpp', '.py', '.xml', '.txt', '.cmake', '.s'):
            add('source/'+p.relative_to(ROOT).as_posix(), p)
    add('source/'+Path(__file__).resolve().relative_to(ROOT).as_posix(), __file__)
    # Exact SDK blobs remain external. Record origin and hash without
    # republishing unresolved ASF licensing or treating SDK code as our IP.
    upstream = {}
    for filename, digest in report['upstream'].items():
        relative = Path(filename).as_posix().split('/sdk/', 1)[1]
        upstream[relative] = dict(sha256=digest,
            url='https://github.com/arduino/ArduinoCore-sam/blob/'+SDK_COMMIT+'/'+relative)
    payload['reports/upstream.json'] = (json.dumps(dict(repository='https://github.com/arduino/ArduinoCore-sam',
        commit=SDK_COMMIT, files=upstream, sourcesBundled=False,
        systemLicenseMarker=report['sdkSystemLicenseMarker']), indent=2)+'\n').encode()
    diagnostics = []
    for index, folder in enumerate(args.diagnostic):
        commands = folder/'commands.json'
        if not commands.exists():
            continue
        rows = json.loads(commands.read_text(encoding='utf-8'))
        diagnostics.append(dict(path=str(folder.resolve()), acceptance=False, commandsSha256=sha(commands)))
        add(f'diagnostics/{index}/commands.json', commands)
        for row in rows:
            log = folder/row['log']; assert sha(log) == row['logSha256']
            add(f'diagnostics/{index}/'+row['log'], log)
    out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    archive = out/'evidencia-texto.zip'
    with ZipFile(archive, 'w', ZIP_DEFLATED) as zipfile:
        for name, data in sorted(payload.items()):
            zipfile.writestr(name, data)
    save(out/'manifesto.json', dict(passed=True, scope='Upstream SAM/CMSIS Reset_Handler, SystemInit, clock calculation and linker in the real Core; not full Arduino initialization',
        sdkCommit=SDK_COMMIT, nativeProviderSha256=native['providerSha256'], nativeProviderReused=True,
        report=dict(path=str(path), sha256=sha(path)), archive=archive.name, archiveSha256=sha(archive),
        textEntries=len(payload), processes=52, firmwareEpochs=104, normalProcesses=48,
        normalEpochs=96, bypassResetProcesses=4, bypassResetEpochs=8,
        upstreamSourcesUnmodified=True, sdkSourcesBundled=False, binaryPayloads=False,
        fullArduinoAcceptance=False, fullAuditComplete=False, diagnostics=diagnostics))
    print(json.dumps(dict(passed=True, entries=len(payload), output=str(out))))


if __name__ == '__main__':
    main()
