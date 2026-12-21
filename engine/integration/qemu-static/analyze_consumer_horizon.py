"""Check strict consumer deadlines, native coupled holds and control responsiveness.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import json
from pathlib import Path
import re
import zipfile

from analyze_scope_flow import archive, sha

RESULTS = Path(__file__).with_name('results')
PREFIX = '2026-12-21-arm-core-consumer-horizon-'


def log(name):
    raw = (RESULTS / (PREFIX + name)).read_bytes()
    return raw.decode('utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig')


def check_matrix(name, fenced):
    data = json.loads((RESULTS / (PREFIX + name)).read_text(encoding='utf-8'))
    assert data['passed'] and data['failure'] is None and not data['onlyOne']
    assert data['consumerFence'] is fenced and len(data['runs']) == 14
    archive(data['sourceArchive'], data['sourceArchiveSha256'], data['sourceBindings'])
    for path, digest in data['binaries'].items():
        assert sha(path) == digest, path
    assert {(run['clock'], run['factor'], run['dynamic']) for run in data['runs']} == {
        (clock, rate, False) for clock in ('legacy', 'rational') for rate in (1, 1.5, 2, 2.5, 3, 0)
    } | {(clock, 1, True) for clock in ('legacy', 'rational')}
    for run in data['runs']:
        assert run['passed'] and run['returncode'] == 0
        assert run['fiberLifecycleConfirmed'] and run['clockConfirmed'] and len(run['samples']) == 8
        assert 'PULADO:' not in run['stdout'] + run['stderr']
        if fenced:
            assert [row['limit'] for row in run['consumerFences']] == [50_000_000, 250_000_000]
            for row in run['consumerFences']:
                assert row['core'] == row['limit'] and row['guest'] <= row['limit'] and row['grant'] <= row['limit']
                assert row['commands'] == 1
            assert run['consumerStops'] == [{'t': 805_000_001, 'now': 805_000_001}]
        else:
            assert not run['consumerFences'] and not run['consumerStops']
    return data


def main():
    report = json.loads((RESULTS / (PREFIX + 'campaign.json')).read_text(encoding='utf-8'))
    assert report['passed'] and report['sourceUnchanged'] and report['binariesUnchanged']
    assert report['nativeBuildExit'] == report['nativeTestExit'] == report['scopeRegressionExit'] == 0
    for name, digest in report['artifacts'].items():
        assert sha(RESULTS / (PREFIX + name)) == digest, name
    manifest = json.loads((RESULTS / (PREFIX + 'source-manifest.json')).read_text(encoding='utf-8'))
    archive(report['sourceArchive'], report['sourceArchiveSha256'], manifest)
    assert len(manifest) == report['sourceCount']
    before = json.loads((RESULTS / (PREFIX + 'native-source-manifest.json')).read_text(encoding='utf-8'))
    archive(report['nativeSourceArchive'], report['nativeSourceArchiveSha256'], before)
    assert {name for name in manifest if manifest[name] != before[name]} == {
        'core/test/core/fpga/FpgaComponentRealGhdlTest.cpp', 'engine/integration/qemu-static/test_three_engine_speed.py'}
    for name, digest in report['binaries'].items():
        assert sha(name) == digest, name
    for name, digest in report['preservedInputs'].items():
        assert sha(name) == digest, name
    native = log('native-test.log')
    assert re.search(r'100% tests passed(?:, 0 tests failed)? out of 12', native)
    assert 'PULADO:' not in native and 'FALHOU:' not in native
    assert 'CONSUMER_SYNC largeStep=1000 first=37 second=61 noRewind=1 sameInstant=1 unbounded=1' in native
    rates = re.findall(r'CONSUMER_WORKER rate=([0-9.]+) zeroHold=1 grants=2 commands=2 pause=1 stop=1', native)
    assert len(rates) == 6 and {float(rate) for rate in rates} == {0, 1, 1.5, 2, 2.5, 3}
    controls = report['controls']
    control_manifest = json.loads((RESULTS / (PREFIX + 'control-source-manifest.json')).read_text(encoding='utf-8'))
    archive(controls['sourceArchive'], controls['sourceArchiveSha256'], control_manifest)
    assert [run['exitCode'] for run in controls['runs']] == [0, 1]
    for run in controls['runs']:
        assert sha(run['binary']) == run['binarySha256']
    assert 'CONSUMER_PROBE expected=37 observed=37 bypass=0' in log('control-positive.log')
    assert 'CONSUMER_PROBE expected=37 observed=1000 bypass=1' in log('control-negative.log')
    with zipfile.ZipFile(controls['sourceArchive']) as sources:
        normal = sources.read('core/src/simulation/Scheduler.cpp').decode('utf-8').replace('\r\n', '\n')
        negative = sources.read('controls/consumer-horizon-negative/Scheduler.cpp').decode('utf-8').replace('\r\n', '\n')
        block = '''        if(m_consumerAdvanceLimit) {
            const uint64_t limit=refreshConsumerAdvanceLimit();
            if(limit<targetTimeNs) targetTimeNs=std::max(limit,m_nowNs);
            if(m_nowNs==stepStartNs && targetTimeNs<=m_nowNs && !due(m_nowNs)) break;
        }
'''
        assert normal.count(block) == 1 and normal.replace(block, '') == negative
    baseline, fenced = check_matrix('baseline.json', False), check_matrix('fenced.json', True)
    for left, right in zip(baseline['runs'], fenced['runs']):
        assert (left['clock'], left['factor'], left['dynamic']) == (right['clock'], right['factor'], right['dynamic'])
        assert left['samples'] == right['samples']
    for data in (baseline, fenced):
        assert all(manifest[name] == digest for name, digest in data['sourceBindings'].items() if name in manifest)
    prior_manifest = json.loads((RESULTS / report['frontendSourceManifest']).read_text(encoding='utf-8'))
    assert all(manifest[name] == digest for name, digest in prior_manifest.items() if name.startswith('extension/'))
    profiles = json.loads((RESULTS / (PREFIX + 'profile-index.json')).read_text(encoding='utf-8'))
    assert len(profiles) == 4 and all(run['exitCode'] == 0 for run in profiles)
    assert {(run['profile'], run['test']) for run in profiles} == {
        (profile, test) for profile in ('desktop', 'shared-host') for test in ('electrical', 'cursor')}
    for profile in ('desktop', 'shared-host'):
        assert f'Electrical flow real Core: PASS profile={profile}' in log(profile + '-electrical.log')
        assert 'retainedAfterRemove=1' in log(profile + '-electrical.log')
        assert f'Instrument history real Core: PASS profile={profile}' in log(profile + '-cursor.log')
    assert log('scope-regression.log').count('SCOPE_FLOW rate=') == 6
    assert 'Scope real Core: PASS' in log('scope-regression.log')
    print('Consumer horizon: PASS (strict Core fence, 28 real coupled holds, 14 held stops and 112 identical samples)')


if __name__ == '__main__':
    main()
