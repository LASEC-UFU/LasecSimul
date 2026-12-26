"""Read declared-input evidence without loading or executing native binaries.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile


def verify(directory):
    if not __debug__:
        raise RuntimeError('Run without -O')
    manifest = json.loads((directory / 'manifesto.json').read_text(encoding='utf-8'))
    archive = directory / manifest['archive']
    assert hashlib.sha256(archive.read_bytes()).hexdigest() == manifest['archiveSha256']
    with ZipFile(archive) as bundle:
        assert len(bundle.namelist()) == len(set(bundle.namelist()))
        assert set(bundle.namelist()) == set(manifest['entrySha256'])
        payload = {name: bundle.read(name) for name in bundle.namelist()}
    for name, data in payload.items():
        assert hashlib.sha256(data).hexdigest() == manifest['entrySha256'][name], name
        data.decode('utf-8')
        assert b'\0' not in data
    reports = {name: json.loads(payload['reports/' + name + '.json'])
               for name in ('campaign', 'main', 'editor', 'ctest')}
    assert all(report['passed'] for report in reports.values())
    campaign, main, editor, ctest = (reports[name] for name in ('campaign', 'main', 'editor', 'ctest'))
    assert campaign['functionalProcesses'] == 114 and campaign['negativeControls'] == 6
    assert campaign['inputDomainScenarios'] == 66 and campaign['inputSourceRaces'] == 400
    assert campaign['acceptedScenarios'] == 280 and campaign['ingressRaces'] == 4000
    assert campaign['declaredInputWindowsImplemented'] and not campaign['futureTimeAccepted']
    assert not campaign['continuousBatchReservationImplemented'] and not campaign['throughputMeasured']
    expected_mutants = {'omit-validation', 'omit-participant', 'allow-future',
                        'missing-input-kind', 'omit-input-cancel', 'accept-stale-input'}
    assert set(campaign['mutants']) == expected_mutants
    commands = {row['name']: row for row in campaign['commands']}
    assert len(commands) == len(campaign['commands'])

    def log(name):
        row = commands[name]
        entry = manifest['campaignLogs'][name]
        data = payload[entry]
        assert hashlib.sha256(data).hexdigest() == campaign['artifacts'][row['log']]
        return row, data.decode('utf-8')

    assert len(campaign['cases']) == 114
    seen = set()
    for case in campaign['cases']:
        assert case['compiler'] in ('gcc', 'msvc')
        assert case['kind'] in {'accepted', 'inputdomain', 'nativedomain', 'nativeaccess', 'nativecommit',
                                'accessinterrupt', 'access', 'interrupt', 'poll', 'frontier', 'retention', 'general'}
        kind = case['kind']
        if kind == 'accepted':
            suffix = 'accepted-' + str(case['repeat'])
        elif kind == 'inputdomain':
            suffix = 'input-domain'
        elif kind in ('nativeaccess', 'nativecommit', 'nativedomain'):
            prefix = 'native-domain' if kind == 'nativedomain' else kind
            suffix = f"{prefix}-{case['hz']}-{case['mode']}"
        else:
            suffix = 'regression-' + kind
        name = case['compiler'] + '-' + suffix
        assert name not in seen
        seen.add(name)
        row, body = log(name)
        assert row['returncode'] == 0
        if kind == 'accepted':
            assert 'scenarios=14 ingressRaces=200 futureTimeAccepted=0' in body
        if kind in ('nativeaccess', 'nativecommit'):
            assert 'RAM=128KiB registers=16 exactClock=1' in body
    for compiler in ('gcc', 'msvc'):
        row, body = log(compiler + '-input-domain')
        assert row['returncode'] == 0
        assert 'scenarios=33 sourceRaces=200 futureTimeAccepted=0' in body
        for hz in (12000000, 16000000, 168000000):
            for mode in ('closed', 'change', 'unknown', 'stale', 'missing'):
                row, body = log(f'{compiler}-native-domain-{hz}-{mode}')
                runs, writes = int(mode in ('closed', 'change')), int(mode == 'change')
                marker = (f'hz={hz} RAM=128KiB registers=17 exactClock=1 futureTimeAccepted=0 '
                          f'privateRuns={runs} acceptedWrites={writes}')
                assert row['returncode'] == 0 and marker in body
                assert 'RCU callbacks drained and thread joined; pending=0' in body
    for name in expected_mutants:
        row, body = log('gcc-negative-' + name)
        assert row['returncode'] == 1
        assert ('input domain line' if name in {'missing-input-kind', 'omit-input-cancel', 'accept-stale-input'}
                else 'accepted commit line') in body
    assert main['productionMain'] and main['compilerJobs'] == 1
    header = next(file for file in main['inputs'] if file.replace('\\', '/').endswith('/simulation/InputDomain.hpp'))
    assert hashlib.sha256(payload['source/core/src/simulation/InputDomain.hpp']).hexdigest() == main['inputs'][header]
    assert editor['core'] == main['core'] and editor['productionMain'] and editor['baselineHistoriesEqual']
    assert editor['epochs'] == 28 and editor['positiveProcesses'] == 7 and editor['negativeProcesses'] == 1
    assert editor['requestedRates'] == ['0', '1', '1.5', '2', '2.5', '3', 'switch']
    assert editor['sdkPathRemoved'] and not editor['globalSettingsChanged']
    assert ctest['tests'] == 2 and ctest['mainArtifactsUnchanged']
    for name, report in reports.items():
        for file, entry in manifest['textArtifacts'][name].items():
            assert hashlib.sha256(payload[entry]).hexdigest() == report['artifacts'][file]
    assert not manifest['futureTimeAccepted'] and not manifest['fullAuditComplete']
    return dict(passed=True, functionalProcesses=114, negativeControls=6,
                nativeInputDomainProcesses=30, editorEpochs=28, ctestTests=2, futureTimeAccepted=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    print(json.dumps(verify(parser.parse_args().directory)))
