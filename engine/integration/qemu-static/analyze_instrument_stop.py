"""Verify frozen native instrument stop/tail evidence.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re

from analyze_scope_flow import archive, sha

RESULTS = Path(__file__).with_name('results')
PREFIX = '2026-12-21-arm-core-instrument-stop-'


def log(name):
    raw = (RESULTS / (PREFIX + name)).read_bytes()
    return raw.decode('utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig')


def main():
    report = json.loads((RESULTS / (PREFIX + 'campaign.json')).read_text(encoding='utf-8'))
    assert report['passed'] and report['sourceUnchanged']
    assert report['nativeBuildExit'] == report['extensionBuildExit'] == report['nativeTestExit'] == 0
    for name, digest in report['artifacts'].items():
        assert sha(RESULTS / (PREFIX + name)) == digest, name
    manifest = json.loads((RESULTS / (PREFIX + 'source-manifest.json')).read_text(encoding='utf-8'))
    assert len(manifest) == report['sourceCount']
    archive(report['sourceArchive'], report['sourceArchiveSha256'], manifest)
    for name, digest in report['binaries'].items():
        assert sha(name) == digest, name
    for name, digest in report['preservedInputs'].items():
        assert sha(name) == digest, name
    extension = report['extensionBuild']
    assert sha(extension['manifest']) == extension['manifestSha256']
    extension_manifest = json.loads(Path(extension['manifest']).read_text(encoding='utf-8'))
    archive(extension['sourceArchive'], extension['sourceArchiveSha256'], extension_manifest)
    assert set(manifest) == set(extension_manifest)
    assert {name for name in manifest if manifest[name] != extension_manifest[name]} == {
        'core/src/components/meters/LogicAnalyzer.hpp',
        'core/test/logic_analyzer_vector_test.cpp',
        'core/test/simulide_sources_meters_test.cpp',
    }, 'Only native inputs changed after the extension build and JS unit tests'
    intermediate = report['intermediateObservation']
    assert intermediate['nativeTestExit'] == 8
    intermediate_manifest = json.loads((RESULTS / (PREFIX + 'intermediate-source-manifest.json')).read_text(encoding='utf-8'))
    archive(intermediate['sourceArchive'], intermediate['sourceArchiveSha256'], intermediate_manifest)
    for name, digest in intermediate['binaries'].items():
        assert sha(name) == digest, name
    assert {name for name in manifest if manifest[name] != intermediate_manifest[name]} == {
        'core/test/simulide_sources_meters_test.cpp',
    }, 'Production code is identical to the observation with outdated test expectations'
    assert 'FALHOU: LogicAnalyzer: nova época contabiliza a limpeza dos dados anteriores' in log('intermediate-native-test.log')
    assert 'FALHOU: LogicAnalyzer: worker publica histórico e contadores na mesma época, mesmo pausado' in log('intermediate-native-test.log')
    negative = report['negativeCase']
    assert negative['exitCode'] == 1 and sha(negative['binary']) == negative['binarySha256']
    prior = json.loads((RESULTS / negative['sourceCampaign']).read_text(encoding='utf-8'))
    prior_manifest = json.loads((RESULTS / negative['sourceManifest']).read_text(encoding='utf-8'))
    archive(prior['sourceArchive'], prior['sourceArchiveSha256'], prior_manifest)
    assert negative['binarySha256'] in prior['binaries'].values()
    assert '5 !== 6' in log('negative.log') and 'INSTRUMENT_INITIAL' in log('negative.log')
    native = log('native-test.log')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 9', native)
    assert 'INSTRUMENT_CLOSE immutable=1 finalTail=1 duplicateStop=1 restartAtZero=1 wireOwnershipReset=1 failures=0' in native
    assert 'FALHOU:' not in native and 'PULADO:' not in native
    units = json.loads((RESULTS / (PREFIX + 'unit-index.json')).read_text(encoding='utf-8'))
    assert len(units) == 8 and all(run['exitCode'] == 0 for run in units)
    assert 'Resultado: 14 passaram, 0 falharam' in log('unit.log')
    profiles = json.loads((RESULTS / (PREFIX + 'profile-index.json')).read_text(encoding='utf-8'))
    assert [run['profile'] for run in profiles] == ['desktop', 'shared-host']
    assert all(run['exitCode'] == 0 for run in profiles)
    for profile in ('desktop', 'shared-host'):
        text = log(profile + '.log')
        assert 'INSTRUMENT_STOP finalTail=1 bytesStable=1 duplicateStop=1 cursorDrain=1' in text
        assert f'INSTRUMENT_WORKER_STOP profile={profile} pausedOpen=1 finalTail=1 bytesStable=1' in text
        assert f'Instrument history real Core: PASS profile={profile}' in text
        rates = re.findall(r'INSTRUMENT_LIVE profile=' + profile + r' rate=([0-9.]+) coherent=1 grid=1000 pause=1', text)
        assert len(rates) == 6 and {float(rate) for rate in rates} == {0, 1, 1.5, 2, 2.5, 3}
    scope = log('scope-regression.log')
    assert scope.count('SCOPE_FLOW rate=') == 6 and 'Scope real Core: PASS' in scope
    assert report['scopeRegressionExit'] == 0
    print('Instrument stop: PASS (immutable final tail, cursor drain, restart, profiles and Scope regression)')


if __name__ == '__main__':
    main()
