"""Publish/verify text-only evidence of the private unit-grant TB experiment.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import statistics
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[3]
STATE_FIELDS = ('units', 'warmup', 'startCycles', 'endCycles', 'ramBytes', 'ramSnapshots', 'startClock', 'clock', 'startRegs', 'regs')


def sha(file):
    return hashlib.sha256(Path(file).read_bytes()).hexdigest()


def save(file, value):
    Path(file).write_bytes((json.dumps(value, indent=2) + '\n').encode())


def verify(directory):
    directory = Path(directory)
    manifest = json.loads((directory / 'manifesto.json').read_text())
    assert manifest['passed'] and manifest['privateCandidate'] and not manifest['productionProviderPromoted']
    assert not manifest['sdkBodiesPublished'] and not manifest['pcTelemetryPublished'] and not manifest['fullAuditComplete']
    assert manifest['archive'] == 'evidencia-texto.zip'
    assert sha(directory / manifest['archive']) == manifest['archiveSha256']
    with ZipFile(directory / manifest['archive']) as archive:
        assert archive.testzip() is None
        assert len(archive.namelist()) == len(set(archive.namelist())) == manifest['textEntries']
        assert set(archive.namelist()) == set(manifest['entrySha256'])
        payload = {}
        for name, digest in manifest['entrySha256'].items():
            path = PurePosixPath(name)
            assert not path.is_absolute() and '..' not in path.parts
            assert path.suffix in ('.py', '.c', '.json', '.log', '.hex')
            data = archive.read(name)
            data.decode('utf-8')
            assert b'\0' not in data and hashlib.sha256(data).hexdigest() == digest
            payload[name] = data
    reports = {name: json.loads(payload['reports/' + name + '.json']) for name in manifest['receiptPaths']}
    assert all(report['passed'] for report in reports.values())

    def artifact(group, file):
        name = manifest['fileEntries'][group][file]
        data = payload[name]
        digest = reports[group]['artifacts'][file]
        if name.startswith('ram/'):
            raw = bytes.fromhex(data.decode())
            assert len(raw) in (131072, 262144) and hashlib.sha256(raw).hexdigest() == digest
            return raw
        assert hashlib.sha256(data).hexdigest() == digest
        return data

    # Receipt hashes remain meaningful after moving the evidence off Windows.
    for child, parents in (('performance', ('candidate', 'core-build')), ('baseline', ('core-build',)),
                           ('profile', ('core-build',)), ('functional', ('candidate', 'reference'))):
        for parent in parents:
            path = manifest['receiptPaths'][parent]
            expected = hashlib.sha256(payload['reports/' + parent + '.json']).hexdigest()
            assert reports[child]['inputs'][path] == expected
    candidate = reports['candidate']
    assert candidate['privateCandidate'] and candidate['nativeObjectReuse'] and not candidate['productionProviderPromoted']
    assert candidate['nativeUnitsRebuilt'] == 1 and candidate['nativeUnitsReused'] == 721
    assert candidate['metadata']['reference'] == candidate['metadata']['candidate']
    assert len(candidate['metadata']['candidate']['exports']) == 205
    assert manifest['candidateProviderSha256'] == candidate['providerSha256'] == candidate['artifacts'][candidate['provider']]
    assert reports['performance']['nativeReportSha256'] == hashlib.sha256(payload['reports/candidate.json']).hexdigest()
    assert reports['baseline']['nativeReportSha256'] == reports['profile']['nativeReportSha256'] == candidate['parentNativeReportSha256']
    functional = reports['functional']
    reference = reports['reference']
    assert functional['functionalProcesses'] == reference['functionalProcesses'] == 232
    assert functional['publicAbiProcesses'] == 8 and functional['toolchains'] == ['gcc', 'msvc']
    expected_commands = {row['name']: row for row in reference['commands']}
    actual_commands = {row['name']: row for row in functional['commands']}
    assert functional['cases'] == reference['cases'] and len(functional['abiCases']) == 8
    for case in functional['cases']:
        name, kind = case['name'], case['kind']
        old, new = expected_commands[name], actual_commands[name]
        assert not old['returncode'] and not new['returncode']
        left, right = artifact('reference', old['log']).decode(), artifact('functional', new['log']).decode()
        assert 'RCU callbacks drained and thread joined; pending=0' in right and 'quarantined' not in right
        if kind == 'loop':
            old_state = json.loads(artifact('reference', old['command'][-2]))
            new_state = json.loads(artifact('functional', new['command'][-2]))
            assert all(old_state[field] == new_state[field] for field in STATE_FIELDS)
            assert artifact('reference', old['command'][-1]) == artifact('functional', new['command'][-1])
        elif kind == 'checkpoint':
            parsed = False
            for prefix in ('coreCheckpointState=', 'prefixState='):
                values = lambda text: [json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                expected, actual = values(left), values(right)
                assert expected == actual
                if expected:
                    assert artifact('reference', old['command'][-1]) == artifact('functional', new['command'][-1])
                    parsed = True
            if not parsed:
                marker = 'Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in name or 'vector-host' in name else 'Exception-transition prefix refused without host effects'
                assert marker in right
        else:
            assert kind == 'save-load'
            values = lambda text: [json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(left) == values(right) and len(values(right)) == 1
    for case in functional['abiCases']:
        row = actual_commands[case['name']]
        text = artifact('functional', row['log']).decode()
        assert not row['returncode'] and 'Idle query client:' in text and 'quarantined' not in text
        assert 'RCU callbacks drained and thread joined; pending=0' in text
    for group in ('baseline', 'performance'):
        report = reports[group]
        assert report['mmioEqual'] and report['ramEqual'] and not report['grantsChanged'] and not report['admissionEnabled']
        windows = report['performance']
        assert len(windows) == 56
        traces, states = [], []
        for row in report['commands']:
            log = row['log']
            # Older performance receipts bind logs in commands, not artifacts.
            data = payload[manifest['fileEntries'][group][log]]
            assert hashlib.sha256(data).hexdigest() == row['logSha256']
            text = data.decode()
            if row['name'].startswith('trace-'):
                rows = [line.split('=', 1)[1].split(',') for line in text.splitlines() if line.startswith('irqMmio=')]
                assert len(rows) == 20006
                assert all(fields[0] == 'W' and fields[3] == '4' for fields in rows)
                assert [(int(fields[2]), int(fields[4])) for fields in rows[:7]] == [
                    (0x40023840, 1), (0x40000028, 0), (0x4000002c, 159), (0x40000014, 1),
                    (0x40000010, 0), (0x4000000c, 1), (0x40000000, 1)]
                assert all(int(fields[2]) == 0x40000010 and int(fields[4]) == 0 for fields in rows[7:])
                assert all(int(b[1]) - int(a[1]) == 10000 for a, b in zip(rows[7:], rows[8:]))
                traces.append(rows)
                states.append(json.loads(artifact(group, row['command'][-1])))
            elif row['name'].startswith('negative-'):
                assert row['returncode'] == row['expected'] == 1
                assert 'before==warmup/(1000000000/hz)-1' in text
        assert len(traces) == len(states) == 4 and all(trace == traces[0] for trace in traces)
        assert all(state == states[0] for state in states)
        for backend in ('exclusive', 'service'):
            ratios = []
            for pair in range(14):
                rows = {row['variant']: row for row in windows if row['pair'] == pair and row['backendName'] == backend}
                assert set(rows) == {'reference', 'candidate'}
                for row in rows.values():
                    assert row['passed'] and row['interrupts'] == 10000 and row['affinityRestored'] and row['shutdownCompleted']
                    assert not row['profileEnabled'] and not row['stateSnapshot']
                    assert abs(row['achievedFactor'] - row['measuredVirtualNs'] / 1e9 / row['wallSeconds']) < 1e-12
                ratios.append(rows['candidate']['achievedFactor'] / rows['reference']['achievedFactor'])
            assert ratios == report['statistics'][backend]['pairedRatios']
            assert statistics.median(ratios) == report['statistics'][backend]['medianPairedRatio']
    profile = reports['profile']
    assert profile['functionalProcesses'] == len(profile['results']) == 12
    assert profile['latencyEstimatesOnly'] and not profile['throughputAcceptance']
    assert profile['privateNativeUnitsPerStride'] == 2 and profile['strides'] == [67, 61]
    for row in profile['results']:
        phases = row['phases']
        calls = phases['cpuExecBody']['calls']
        assert calls > 10000 and phases['cpuExecStart']['calls'] == phases['cpuExecEnd']['calls'] == calls
        assert phases['emptyPair']['calls'] == calls
        assert row['stride'] in (67, 61) and row['backend'] in ('exclusive', 'service')
    for backend in ('exclusive', 'service'):
        for key, median in profile['summary'][backend].items():
            expected = statistics.median(row['phases'][key]['calibratedMeanNs'] for row in profile['results'] if row['backend'] == backend)
            assert expected == median
    return dict(passed=True, measuredWindows=112, functionalProcesses=232, publicAbiProcesses=8,
                profileProcesses=12, textEntries=manifest['textEntries'])


def publish(args):
    names = ('core-build', 'baseline', 'profile', 'candidate', 'performance', 'functional', 'reference')
    paths = {name: getattr(args, name.replace('-', '_')).resolve() for name in names}
    reports = {name: json.loads(file.read_text()) for name, file in paths.items()}
    payload, entries = {}, {name: {} for name in names}

    def add(name, file, digest=None):
        data = Path(file).read_bytes()
        if digest:
            assert hashlib.sha256(data).hexdigest() == digest, file
        data.decode('utf-8')
        assert b'\0' not in data and name not in payload
        payload[name] = data

    for name, report in reports.items():
        assert report['passed']
        for group in ('inputs', 'protected', 'artifacts', 'generated', 'sourceHashes', 'dependencyHashes', 'externalHashes', 'objectHashes', 'linkInputHashes'):
            for file, digest in report.get(group, {}).items():
                assert sha(file) == digest, (name, file)
        add('reports/' + name + '.json', paths[name])
        for row in report['commands']:
            file = Path(row['log'])
            if not file.is_absolute():
                file = paths[name].parent / file
            entry = name + '/logs/' + file.name
            add(entry, file, row.get('logSha256', report.get('artifacts', {}).get(str(file))))
            entries[name][row['log']] = entry
        for file, digest in report['artifacts'].items():
            path = Path(file)
            if path.suffix == '.json':
                entry = name + '/states/' + path.name
                add(entry, path, digest)
                entries[name][file] = entry
            elif path.suffix == '.ram':
                raw = path.read_bytes()
                assert len(raw) in (131072, 262144) and hashlib.sha256(raw).hexdigest() == digest
                entry = 'ram/' + digest + '.hex'
                if entry not in payload:
                    payload[entry] = (raw.hex() + '\n').encode()
                entries[name][file] = entry
            elif path.suffix == '.log':
                entries[name][file] = name + '/logs/' + path.name
    # This is project-owned source. No copied QEMU translation unit is included.
    add('candidate/arm_slice.c', paths['candidate'].parent / 'arm_slice.c')
    add('functional/unit-client.c', paths['functional'].parent / 'unit-client.c')
    for name in ('profile_current_tcg_irq.py', 'probe_unit_tb_hint.py', 'test_unit_tb_hint.py',
                 'publish_unit_tb_hint.py', 'test_io_admission_performance.py', 'build_current_irq_benchmark.py'):
        file = Path(__file__).with_name(name)
        add('source/' + name, file)
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'evidencia-texto.zip'
    with ZipFile(archive, 'x', ZIP_DEFLATED) as zipped:
        for name, data in sorted(payload.items()):
            zipped.writestr(name, data)
    save(args.output / 'manifesto.json', dict(passed=True, receiptPaths={name: str(path) for name, path in paths.items()},
        fileEntries=entries, archive=archive.name, archiveSha256=sha(archive), textEntries=len(payload),
        entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in sorted(payload.items())},
        privateCandidate=True, productionProviderPromoted=False, sdkBodiesPublished=False, pcTelemetryPublished=False,
        fullAuditComplete=False, candidateProviderSha256=reports['candidate']['providerSha256'],
        functionalProcesses=232, publicAbiProcesses=8, measuredWindows=112, profileProcesses=12))
    print(json.dumps(verify(args.output)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--verify', type=Path)
    for name in ('core-build', 'baseline', 'profile', 'candidate', 'performance', 'functional', 'reference', 'output'):
        parser.add_argument('--' + name, type=Path)
    args = parser.parse_args()
    if args.verify:
        print(json.dumps(verify(args.verify)))
    else:
        assert all(getattr(args, name) is not None for name in ('core_build', 'baseline', 'profile', 'candidate', 'performance', 'functional', 'reference', 'output'))
        publish(args)
