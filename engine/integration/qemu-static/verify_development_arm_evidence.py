"""Verify the text-only F411 development evidence without loading executable code.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
from zipfile import ZipFile


def verify(directory):
    directory = Path(directory)
    manifest = json.loads((directory / 'manifesto.json').read_text(encoding='utf-8'))
    assert manifest['passed'] and manifest['finalLayoutEpochs'] == 28
    assert not any(manifest[name] for name in ('binaryBodiesPublished', 'pcTelemetryPublished',
        'throughputMeasured', 'fullAuditComplete', 'globalSettingsChanged', 'sdkPathRequired'))
    assert manifest['archive'] == 'evidencia-texto.zip'
    archive = directory / manifest['archive']
    assert hashlib.sha256(archive.read_bytes()).hexdigest() == manifest['archiveSha256']
    with ZipFile(archive) as zipped:
        assert zipped.testzip() is None
        assert len(zipped.namelist()) == len(set(zipped.namelist())) == manifest['textEntries']
        assert set(zipped.namelist()) == set(manifest['entrySha256'])
        payload = {}
        for name, digest in manifest['entrySha256'].items():
            path = PurePosixPath(name)
            assert not path.is_absolute() and '..' not in path.parts
            assert path.suffix in ('.py', '.ts', '.json', '.log')
            data = zipped.read(name)
            assert b'\0' not in data and hashlib.sha256(data).hexdigest() == digest
            data.decode('utf-8')
            payload[name] = data
    reports = {name: json.loads(payload['reports/' + name + '.json']) for name in manifest['receiptPaths']}
    assert all(report['passed'] for report in reports.values())
    for child, parents in (('editor', ('main', 'runtime')), ('bundle', ('main', 'runtime', 'editor')),
                           ('relocated-editor', ('bundle',))):
        for parent in parents:
            expected = hashlib.sha256(payload['reports/' + parent + '.json']).hexdigest()
            assert reports[child]['inputs'][manifest['receiptPaths'][parent]] == expected
    bundle = reports['bundle']
    assert manifest['core'] == bundle['core'] and manifest['provider'] == bundle['provider']
    assert bundle['artifacts'][bundle['core']] == manifest['coreSha256']
    assert bundle['artifacts'][bundle['provider']] == manifest['providerSha256']
    runtime = json.loads(payload['bundle/runtime.json'])
    assert runtime['files'][runtime['core']] == manifest['coreSha256']
    assert runtime['files'][runtime['provider']] == manifest['providerSha256']
    assert len(runtime['files']) == 2 and not runtime['sdkPathRequired']
    assert reports['relocated-editor']['core'] == bundle['core']
    assert reports['relocated-editor']['provider'] == bundle['provider']
    assert reports['editor']['core'] == reports['main']['core']
    assert reports['editor']['provider'] == reports['runtime']['provider']
    assert reports['main']['artifacts'][reports['main']['core']] == manifest['coreSha256']
    assert reports['runtime']['providerSha256'] == manifest['providerSha256']
    rates = ['0', '1', '1.5', '2', '2.5', '3', 'switch']
    assert manifest['requestedRates'] == rates
    for name in ('editor', 'relocated-editor'):
        report = reports[name]
        assert report['epochs'] == 28 and report['positiveProcesses'] == 7 and report['negativeProcesses'] == 1
        assert report['requestedRates'] == rates and report['baselineHistoriesEqual']
        assert report['sdkPathRemoved'] and report['vscodeSurfaceMocked'] and not report['throughputMeasured']
        assert len(report['histories']) == 7 and len(report['commands']) == 8
        digital_rows = analog_rows = 0
        for index, rate in enumerate(rates):
            history = json.loads(payload[name + '/histories/history-' + rate + '.json'])
            expected = json.loads(payload['reference/history-' + rate + '.json'])
            assert history == expected == report['histories'][index]
            assert history['rate'] == rate and history['epochs'] == 4
            assert len(history['histories']) == 2
            for trace, epoch, generation in zip(history['histories'], (0, 2), (1, 3)):
                assert trace['epoch'] == epoch and trace['generation'] == generation
                assert trace['rows'] == trace['analogRows'] == 601
                assert trace['transitions'] == [dict(ns=ns, value=value) for ns, value in
                    ((40000, '1'), (3040000, '0'), (6040000, '1'), (8040000, '0'))]
                digital_rows += trace['rows']
                analog_rows += trace['analogRows']
        assert digital_rows == report['digitalRows'] == 8414
        assert analog_rows == report['analogRowsPerChannel'] == 8414
        for index, command in enumerate(report['commands']):
            log = payload[name + '/logs/' + command['log'].replace('\\', '/').rsplit('/', 1)[-1]]
            assert hashlib.sha256(log).hexdigest() == command['logSha256']
            body = log.decode('utf-8')
            if index < 7:
                assert not command['returncode'] and not command['expectedFailure']
                assert 'F411 EDITOR passed=1 epochs=4 HAL=2' in body
                assert 'GPIO=8 shutdown=clean' in body and 'quarantined' not in body
            else:
                assert command['returncode'] and command['expectedFailure']
                assert 'AssertionError' in body and '+ []' in body and 'F411 EDITOR passed=1' not in body
    assert reports['editor']['histories'] == reports['relocated-editor']['histories']
    return dict(passed=True, textEntries=manifest['textEntries'], finalLayoutEpochs=28)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    print(json.dumps(verify(parser.parse_args().directory)))
