"""Check rebuilt unit-TB runtime evidence as data without loading a provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path, PurePosixPath
import statistics
from zipfile import ZipFile

STATE_FIELDS = ('units', 'warmup', 'startCycles', 'endCycles', 'ramBytes', 'ramSnapshots', 'startClock', 'clock', 'startRegs', 'regs')


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify(directory):
    directory = Path(directory)
    manifest = json.loads((directory / 'manifesto.json').read_text())
    assert manifest['passed'] and manifest['sourceUnits'] == 722 and not manifest['nativeObjectReuse']
    assert not any(manifest[name] for name in ('sdkBodiesPublished', 'binaryBodiesPublished', 'pcTelemetryPublished', 'fullAuditComplete'))
    assert manifest['archive'] == 'evidencia-texto.zip'
    assert digest((directory / manifest['archive']).read_bytes()) == manifest['archiveSha256']
    with ZipFile(directory / manifest['archive']) as archive:
        assert archive.testzip() is None
        assert len(archive.namelist()) == len(set(archive.namelist())) == manifest['textEntries']
        assert set(archive.namelist()) == set(manifest['entrySha256'])
        payload = {}
        for name, expected in manifest['entrySha256'].items():
            path = PurePosixPath(name)
            assert not path.is_absolute() and '..' not in path.parts
            assert path.suffix in ('.py', '.c', '.cpp', '.h', '.inc', '.def', '.S', '.ts', '.json', '.log', '.txt', '.hex')
            data = archive.read(name)
            assert b'\0' not in data and digest(data) == expected
            data.decode('utf-8')
            payload[name] = data
    reports = {name: json.loads(payload['reports/' + name + '.json']) for name in manifest['receiptPaths']}
    assert all(report['passed'] for report in reports.values())

    def artifact(group, file):
        entry = manifest['fileEntries'][group][file]
        data = payload[entry]
        if entry.startswith('ram/'):
            data = bytes.fromhex(data.decode())
            assert len(data) in (131072, 262144)
        assert digest(data) == reports[group]['artifacts'][file], (group, file)
        return data

    def log(group, row):
        data = payload[manifest['logEntries'][group][row['name']]]
        expected = row.get('logSha256', reports[group].get('artifacts', {}).get(row.get('log')))
        assert expected and digest(data) == expected
        return data.decode('utf-8')

    native, acceptance = reports['native'], reports['acceptance']
    execution = json.loads(payload['rebuild/execution.json'])
    assert execution['passed'] and execution['pythonBytecodeDisabled']
    assert execution['reportSha256'] == digest(payload['reports/native.json'])
    assert execution['bundleManifestSha256'] == manifest['bundleManifestSha256']
    assert execution['command'][execution['command'].index('--jobs') + 1] == '1'
    bundle_manifest = json.loads(payload['rebuild/bundle.json'])
    assert digest(payload['rebuild/bundle.json']) == manifest['bundleManifestSha256']
    assert len(bundle_manifest['files']) == manifest['bundleFiles'] == 1735
    assert bundle_manifest['ownedUpdateSha256'] == manifest['profileSha256']
    profile = json.loads(payload['profile/owned-update.json'])
    assert digest(payload['profile/owned-update.json']) == manifest['profileSha256'] and profile['version'] == 8
    source_digest = digest(payload['source/engine/cpu/tcg/arm_slice.c'])
    assert profile['updates']['fs/project/engine/cpu/tcg/arm_slice.c']['afterSha256'] == source_digest
    assert any(file.replace('\\', '/').endswith('/arm_slice.c') and expected == source_digest for file, expected in native['sourceHashes'].items())
    configuration = json.loads(payload['rebuild/configuration-report.json'])
    generation = json.loads(payload['rebuild/generation-report.json'])
    assert configuration['passed'] and configuration['generatedHeaders'] == 6
    assert configuration['compilerDescriptorsEqual'] == 2090 and configuration['freshGeneratorCommandsMatched'] == 287
    assert generation['passed'] and generation['requiredOutputs'] == 632 and generation['decoderGraphsChecked'] == 1427
    assert native['sourceUnits'] == len(native['commands']) == len(native['objectHashes']) == 722
    assert not native['nativeObjectReuse'] and native['providerSha256'] == manifest['providerSha256']
    assert native['ownedUpdate']['ownedUpdateSha256'] == manifest['profileSha256']
    compiled = [row for row in native['executions'] if row['name'].startswith('compile-')]
    assert len(compiled) == 722 and {row['name'] for row in compiled} == {'compile-%04d' % index for index in range(722)}
    for row in native['executions']:
        assert not row['returncode']
        for stream in ('stderr', 'stdout'):
            data = payload[manifest['nativeLogs'][row['name']][stream]]
            assert digest(data) == row[stream + 'Sha256']
    assert reports['verification']['nativeReportSha256'] == digest(payload['reports/native.json'])
    assert reports['verification']['exports']['parent'] == reports['verification']['exports']['rebuilt']
    assert len(reports['verification']['exports']['rebuilt']) == 205 and reports['verification']['ownedSourceUpdates'] == 37
    for name, file in acceptance['stages'].items():
        assert file == manifest['receiptPaths'][name]
        assert digest(payload['reports/' + name + '.json']) == acceptance['artifacts'][file]
    assert len(acceptance['stages']) == len(acceptance['commands']) == 11
    for left, right in zip(acceptance['commands'], acceptance['commands'][1:]):
        assert datetime.fromisoformat(left['completedUtc']) <= datetime.fromisoformat(right['startedUtc'])
    for name in ('verification', 'functional', 'guards', 'sam3x', 'performance', 'runtime'):
        assert reports[name]['inputs'][manifest['receiptPaths']['native']] == digest(payload['reports/native.json'])
    assert reports['main']['productionMain'] and reports['main']['developmentCacheUsed'] and not reports['main']['cleanBuild']
    assert reports['irq-core']['currentCoreObjectGraph'] and reports['irq-core']['productObjectsRebuilt'] == 0
    assert reports['profile-controls']['negativeControls'] == reports['parent-profile-controls']['negativeControls'] == 8
    assert len(reports['bundle-controls']['controls']) == 15
    functional, reference = reports['functional'], reports['reference']
    assert functional['inputs'][manifest['receiptPaths']['reference']] == digest(payload['reports/reference.json'])
    assert reports['editor']['inputs'][manifest['receiptPaths']['editor-reference']] == digest(payload['reports/editor-reference.json'])
    assert functional['functionalProcesses'] == reference['functionalProcesses'] == 232
    assert functional['publicAbiProcesses'] == 8 and functional['unusedUnitExitExercised']
    assert not functional['nativeObjectReuse'] and not functional['privateCandidate']
    assert functional['cases'] == reference['cases'] and len(functional['cases']) == 232
    old_commands = {row['name']: row for row in reference['commands']}
    new_commands = {row['name']: row for row in functional['commands']}
    for case in functional['cases']:
        name, kind = case['name'], case['kind']
        old, new = old_commands[name], new_commands[name]
        assert not old['returncode'] and not new['returncode']
        left, right = log('reference', old), log('functional', new)
        assert 'RCU callbacks drained and thread joined; pending=0' in right and 'quarantined' not in right
        if kind == 'loop':
            a = json.loads(artifact('reference', old['command'][-2]))
            b = json.loads(artifact('functional', new['command'][-2]))
            assert all(a[key] == b[key] for key in STATE_FIELDS)
            assert artifact('reference', old['command'][-1]) == artifact('functional', new['command'][-1])
        elif kind == 'checkpoint':
            parsed = False
            for prefix in ('coreCheckpointState=', 'prefixState='):
                values = lambda text: [json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                a, b = values(left), values(right)
                assert a == b
                if a:
                    assert artifact('reference', old['command'][-1]) == artifact('functional', new['command'][-1])
                    parsed = True
            if not parsed:
                marker = 'Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in name or 'vector-host' in name else 'Exception-transition prefix refused without host effects'
                assert marker in right
        else:
            assert kind == 'save-load'
            values = lambda text: [json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(left) == values(right) and len(values(right)) == 1
    assert len(functional['abiCases']) == 8
    for case in functional['abiCases']:
        row = new_commands[case['name']]
        text = log('functional', row)
        assert not row['returncode'] and 'Idle query client:' in text and 'quarantined' not in text
        assert 'RCU callbacks drained and thread joined; pending=0' in text
    guards = reports['guards']
    assert guards['positiveProcesses'] == guards['negativeProcesses'] == 6
    assert guards['privateUnitsPerProvider'] == 1 and guards['privateProviders'] == 4
    for row in guards['commands']:
        text = log('guards', row)
        assert row['returncode'] == row['expected']
        if row['expected'] == 97:
            assert 'unitTbGuardFailure=' in text
        elif row['name'].endswith('-good'):
            assert 'unitTbGuard=' in text and 'RCU callbacks drained and thread joined; pending=0' in text
            assert 'unitTbGuardFailure=' not in text and 'quarantined' not in text
    sam = reports['sam3x']
    assert sam['processes'] == len(sam['rows']) == 48 and sam['firmwareEpochs'] == 96
    assert sam['coreModel'] == 'cortex-m3' and not sam['fullSam3xAcceptance'] and not sam['arduinoDueAcceptance']
    assert sam['providerSha256'] == native['providerSha256'] and sam['compilerJobs'] == 1
    sam_commands = {row['name']: row for row in sam['commands']}
    for row in sam['rows']:
        text = log('sam3x', sam_commands[row['name']])
        assert row['passed'] and 'SAM3X CORE SESSION passed=1 profileRefusals=4 terminalClosed=1' in text
        assert 'quarantined' not in text and 'shutdown failed' not in text
    performance = reports['performance']
    assert performance['nativeReportSha256'] == digest(payload['reports/native.json'])
    assert performance['inputs'][manifest['receiptPaths']['parent-native']] == digest(payload['reports/parent-native.json'])
    assert performance['mmioEqual'] and performance['ramEqual'] and not performance['grantsChanged']
    assert not performance['admissionEnabled'] and len(performance['performance']) == 56
    traces, states = [], []
    for row in performance['commands']:
        text = log('performance', row)
        assert row['returncode'] == row['expected']
        if row['name'].startswith('trace-'):
            trace = [line.split('=', 1)[1].split(',') for line in text.splitlines() if line.startswith('irqMmio=')]
            assert len(trace) == 20006 and all(item[0] == 'W' and item[3] == '4' for item in trace)
            assert [(int(item[2]), int(item[4])) for item in trace[:7]] == [
                (0x40023840, 1), (0x40000028, 0), (0x4000002c, 159), (0x40000014, 1),
                (0x40000010, 0), (0x4000000c, 1), (0x40000000, 1)]
            assert all(int(item[2]) == 0x40000010 and int(item[4]) == 0 for item in trace[7:])
            assert all(int(b[1]) - int(a[1]) == 10000 for a, b in zip(trace[7:], trace[8:]))
            traces.append(trace)
            states.append(json.loads(artifact('performance', row['command'][-1])))
        elif row['name'].startswith('negative-'):
            assert row['expected'] == 1 and 'before==warmup/(1000000000/hz)-1' in text
    assert len(traces) == len(states) == 4 and all(trace == traces[0] for trace in traces)
    assert all(state == states[0] for state in states)
    for backend in ('exclusive', 'service'):
        ratios = []
        for pair in range(14):
            rows = {row['variant']: row for row in performance['performance'] if row['pair'] == pair and row['backendName'] == backend}
            assert set(rows) == {'reference', 'candidate'}
            for variant, row in rows.items():
                name = f'perf-{pair}-{backend}-{variant}'
                command = next(item for item in performance['commands'] if item['name'] == name)
                text = log('performance', command)
                actual = json.loads(next(line.split('=', 1)[1] for line in text.splitlines() if line.startswith('checkedIrqBench=')))
                assert actual == {key: value for key, value in row.items() if key not in ('pair', 'backendName', 'variant')}
                assert row['interrupts'] == 10000 and row['affinityRestored'] and row['shutdownCompleted']
                assert not row['profileEnabled'] and not row['stateSnapshot']
                assert abs(row['achievedFactor'] - row['measuredVirtualNs'] / 1e9 / row['wallSeconds']) < 1e-12
            ratios.append(rows['candidate']['achievedFactor'] / rows['reference']['achievedFactor'])
        assert ratios == performance['statistics'][backend]['pairedRatios']
        assert statistics.median(ratios) == performance['statistics'][backend]['medianPairedRatio']
        assert sum(ratio > 1 for ratio in ratios) == performance['statistics'][backend]['fasterPairs']
        for block in (0, 1):
            for variant in ('reference', 'candidate'):
                median = statistics.median(row['achievedFactor'] for row in performance['performance']
                    if row['backendName'] == backend and row['variant'] == variant and row['pair'] // 7 == block)
                assert median == performance['statistics'][backend]['blocks'][str(block)][variant]
    bundle, final = reports['bundle'], reports['relocated-editor']
    assert final['core'] == bundle['core'] == acceptance['core']
    assert final['provider'] == bundle['provider'] == acceptance['provider']
    assert final['providerSha256'] == native['providerSha256'] == bundle['artifacts'][bundle['provider']]
    runtime = json.loads(artifact('bundle', bundle['runtimeManifest']))
    assert runtime['files'][runtime['provider']] == native['providerSha256'] and not runtime['sdkPathRequired']
    assert runtime['files'][runtime['core']] == bundle['artifacts'][bundle['core']]
    rates = ['0', '1', '1.5', '2', '2.5', '3', 'switch']
    for group in ('editor', 'relocated-editor'):
        editor = reports[group]
        assert editor['epochs'] == 28 and editor['requestedRates'] == rates and editor['baselineHistoriesEqual']
        assert editor['vscodeSurfaceMocked'] and editor['sdkPathRemoved'] and not editor['throughputMeasured']
        assert editor['positiveProcesses'] == 7 and editor['negativeProcesses'] == 1 and len(editor['commands']) == 8
        for history in editor['histories']:
            name = 'history-' + history['rate'] + '.json'
            file = next(file for file in reports['editor-reference']['artifacts'] if file.replace('\\', '/').rsplit('/', 1)[-1] == name)
            assert history == json.loads(artifact('editor-reference', file))
            current_file = next(file for file in editor['artifacts'] if file.replace('\\', '/').rsplit('/', 1)[-1] == name)
            assert history == json.loads(artifact(group, current_file))
            assert history['epochs'] == 4 and len(history['histories']) == 2
            assert all(trace['rows'] == trace['analogRows'] == 601 for trace in history['histories'])
        assert len(editor['histories']) == 7 and editor['digitalRows'] == editor['analogRowsPerChannel'] == 8414
        for row in editor['commands']:
            text = log(group, row)
            assert 'msys64' not in row['environment']['PATH'].lower()
            if row['expectedFailure']:
                assert row['returncode'] and 'AssertionError' in text and 'F411 EDITOR passed=1' not in text
            else:
                assert not row['returncode'] and 'F411 EDITOR passed=1 epochs=4 HAL=2' in text
                assert 'GPIO=8 shutdown=clean' in text and 'quarantined' not in text
    assert reports['editor']['histories'] == final['histories']
    return dict(passed=True, sourceUnits=722, functionalProcesses=232, publicAbiProcesses=8,
        guardPositiveProcesses=6, guardNegativeProcesses=6, sam3xProcesses=48, measuredWindows=56,
        finalLayoutEpochs=28, textEntries=manifest['textEntries'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    print(json.dumps(verify(parser.parse_args().directory)))
