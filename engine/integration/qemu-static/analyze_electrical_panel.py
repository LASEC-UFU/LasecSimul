"""Verify native electrical panel cursors, processed receipts and retained stop pages.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import zipfile

from analyze_scope_flow import archive, sha

RESULTS = Path(__file__).with_name('results')
PREFIX = '2026-12-21-arm-core-electrical-panel-final-'


def log(name):
    raw = (RESULTS / (PREFIX + name)).read_bytes()
    return raw.decode('utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig')


def main():
    global PREFIX
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix', default=PREFIX)
    PREFIX = parser.parse_args().prefix
    report = json.loads((RESULTS / (PREFIX + 'campaign.json')).read_text(encoding='utf-8'))
    assert report['passed'] and report['sourceUnchanged'] and report['binariesUnchanged']
    assert report['extensionBuildExit'] == report['scopeRegressionExit'] == 0
    for name, digest in report['artifacts'].items():
        assert sha(RESULTS / (PREFIX + name)) == digest, name
    manifest = json.loads((RESULTS / (PREFIX + 'source-manifest.json')).read_text(encoding='utf-8'))
    assert len(manifest) == report['sourceCount']
    archive(report['sourceArchive'], report['sourceArchiveSha256'], manifest)
    if 'previousObservation' in report:
        previous = report['previousObservation']
        prior = json.loads((RESULTS / previous['campaign']).read_text(encoding='utf-8'))
        before_manifest = json.loads((RESULTS / previous['manifest']).read_text(encoding='utf-8'))
        archive(prior['sourceArchive'], prior['sourceArchiveSha256'], before_manifest)
        name = 'extension/src/core/instrumentHistoryDecoder.ts'
        assert {key for key in manifest if manifest[key] != before_manifest[key]} == {name}
        with zipfile.ZipFile(prior['sourceArchive']) as before, zipfile.ZipFile(report['sourceArchive']) as after:
            assert before.read(name).rstrip(b'\r\n') == after.read(name).rstrip(b'\r\n')
        old_root, new_root = Path(previous['binaryRoot']), Path(report['binaryRoot'])
        assert {str(Path(key).relative_to(old_root)): value for key, value in prior['binaries'].items()} == {
            str(Path(key).relative_to(new_root)): value for key, value in report['binaries'].items()}
    for name, digest in report['binaries'].items():
        assert sha(name) == digest, name
    for name, digest in report['preservedInputs'].items():
        assert sha(name) == digest, name
    native = json.loads((RESULTS / report['nativeSourceCampaign']).read_text(encoding='utf-8'))
    native_manifest = json.loads((RESULTS / report['nativeSourceManifest']).read_text(encoding='utf-8'))
    archive(native['sourceArchive'], native['sourceArchiveSha256'], native_manifest)
    native_names = [name for name in native_manifest if not name.startswith('extension/')]
    assert len(native_names) == report['unchangedNativeInputs']
    assert all(manifest[name] == native_manifest[name] for name in native_names)
    assert report['nativeBinarySha256'] in native['binaries'].values()
    assert report['nativeBinarySha256'] == sha(report['nativeBinary'])
    assert 'Webview ESM imports resolved.' in log('extension-build.log')
    units = json.loads((RESULTS / (PREFIX + 'unit-index.json')).read_text(encoding='utf-8'))
    assert len(units) == 12 and len({run['test'] for run in units}) == 12
    assert all(run['exitCode'] == 0 for run in units)
    for marker in ('Electrical history flow: PASS', 'Electrical history buffer: PASS (9216 retained rows',
                   'Electrical window: PASS (actual HTML handler', 'Electrical panels: PASS (actual adapter',
                   'Resultado: 14 passaram, 0 falharam'):
        assert marker in log('unit.log'), marker
    profiles = json.loads((RESULTS / (PREFIX + 'profile-index.json')).read_text(encoding='utf-8'))
    assert len(profiles) == 4 and all(run['exitCode'] == 0 for run in profiles)
    assert {(run['profile'], run['test']) for run in profiles} == {
        (profile, test) for profile in ('desktop', 'shared-host') for test in ('electrical', 'cursor')}
    for profile in ('desktop', 'shared-host'):
        text = log(profile + '-electrical.log')
        assert f'ELECTRICAL_NATIVE profile={profile} analog=9 digital=9 processedOnly=1 retry=1 finalTail=1 restart=1 values=1 uninitialized=1 retainedAfterRemove=1' in text
        assert f'Electrical flow real Core: PASS profile={profile}' in text
        cursor = log(profile + '-cursor.log')
        assert 'INSTRUMENT_STOP finalTail=1 bytesStable=1 duplicateStop=1 cursorDrain=1' in cursor
        assert 'INSTRUMENT_ASYNC frames=40 coherent=1 paused=1' in cursor
        rates = re.findall(r'INSTRUMENT_LIVE profile=' + profile + r' rate=([0-9.]+) coherent=1 grid=1000 pause=1', cursor)
        assert len(rates) == 6 and {float(rate) for rate in rates} == {0, 1, 1.5, 2, 2.5, 3}
        assert f'Instrument history real Core: PASS profile={profile}' in cursor
    assert log('scope-regression.log').count('SCOPE_FLOW rate=') == 6
    assert 'Scope real Core: PASS' in log('scope-regression.log')
    negative = report['negativeObservation']
    before = json.loads((RESULTS / (PREFIX + 'negative-source-manifest.json')).read_text(encoding='utf-8'))
    archive(negative['sourceArchive'], negative['sourceArchiveSha256'], before)
    assert negative['sourceUnchanged'] and negative['binariesUnchanged']
    for name, digest in negative['binaries'].items():
        assert sha(name) == digest, name
    assert negative['nativeBinarySha256'] == report['nativeBinarySha256']
    for profile in ('desktop', 'shared-host'):
        assert negative['exitCodes'][profile] == 1
        assert 'The value of "offset" is out of range' in log('negative-' + profile + '.log')
        assert 'Received 304' in log('negative-' + profile + '.log')
    with zipfile.ZipFile(report['sourceArchive']) as sources:
        lifecycle = sources.read('extension/src/core/coreLifecycle.ts').decode('utf-8')
        assert lifecycle.index('await ElectricalInstrumentPanel.freezeNativeHistories(state.coreClient)') < lifecycle.index('const existingInstanceIds =')
        assert 'state.simulationStatus !== "stopped" && !stopOperationPending' in lifecycle
    print('Electrical panel: PASS (processed pages, retained stop tail, actual HTML/adapter and native IPC profiles)')


if __name__ == '__main__':
    main()
