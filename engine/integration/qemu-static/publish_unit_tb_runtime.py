"""Publish the fresh unit-TB build, acceptance sequence and complete state data.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from native_packet_sdk import sha, save
from native_unit_tb_update import PROFILE_SHA256
from test_context_retirement import verify as verify_native
from test_service_api import ROOT
from verify_unit_tb_runtime_evidence import verify


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'parent-native', 'acceptance', 'reference', 'editor-reference', 'update', 'bundle',
                 'profile-controls', 'parent-profile-controls', 'bundle-controls', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    acceptance = json.loads(args.acceptance.read_text())
    assert acceptance['passed']
    paths = {name: getattr(args, name.replace('-', '_')).resolve() for name in ('native', 'parent-native', 'acceptance',
        'reference', 'editor-reference', 'profile-controls', 'parent-profile-controls', 'bundle-controls')}
    paths.update({name: Path(file) for name, file in acceptance['stages'].items()})
    reports = {name: json.loads(file.read_text()) for name, file in paths.items()}
    native = reports['native']
    assert native['sourceUnits'] == 722 and not native['nativeObjectReuse']
    verify_native(native)
    verify_native(reports['parent-native'])
    assert sha(args.update) == PROFILE_SHA256 == native['ownedUpdate']['ownedUpdateSha256']
    owned = json.loads(args.update.read_text())
    name = 'fs/project/engine/cpu/tcg/arm_slice.c'
    source = next(Path(file) for file in native['sourceHashes'] if Path(file).name == 'arm_slice.c')
    assert sha(source) == owned['updates'][name]['afterSha256'] == sha(ROOT / 'engine/cpu/tcg/arm_slice.c')
    assert reports['functional']['inputs'][str(paths['reference'])] == sha(paths['reference'])
    assert reports['editor']['inputs'][str(paths['editor-reference'])] == sha(paths['editor-reference'])
    payload, file_entries, log_entries, native_logs, historical_differences = {}, {}, {}, {}, {}

    def add(name, file, expected=None):
        data = Path(file).read_bytes()
        if expected:
            assert hashlib.sha256(data).hexdigest() == expected, file
        data.decode('utf-8')
        assert b'\0' not in data
        if name in payload:
            assert payload[name] == data
        else:
            payload[name] = data
        return name

    def content(file, expected=None, suffix=None):
        file = Path(file)
        return add('data/' + sha(file) + (suffix or file.suffix), file, expected)

    for group, report in reports.items():
        assert report['passed'], group
        for category in ('inputs', 'protected', 'artifacts', 'generated', 'sourceHashes', 'dependencyHashes', 'externalHashes', 'objectHashes', 'linkInputHashes'):
            for file, expected in report.get(category, {}).items():
                # Baselines describe their own source revision, not today's
                # working tree. Their receipt bytes are bound by the fresh
                # replay/editor, and every baseline artifact remains strict.
                if group in ('reference', 'editor-reference') and category != 'artifacts':
                    actual = sha(file) if Path(file).is_file() else None
                    if actual != expected:
                        historical_differences.setdefault(group, {})[file] = dict(recordedSha256=expected, currentSha256=actual)
                    continue
                assert sha(file) == expected, (group, file)
        add('reports/' + group + '.json', paths[group])
        file_entries[group], log_entries[group] = {}, {}
        for row in report.get('commands', []):
            if 'log' not in row:
                continue
            file = Path(row['log'])
            if not file.is_absolute():
                file = paths[group].parent / file
            expected = row.get('logSha256', report.get('artifacts', {}).get(str(file)))
            assert expected, (group, file)
            entry = content(file, expected, '.log')
            log_entries[group][row['name']] = entry
            file_entries[group][str(file)] = entry
        for file, expected in report.get('artifacts', {}).items():
            path = Path(file)
            if path.suffix in ('.log', '.json'):
                file_entries[group][file] = content(path, expected)
            elif path.suffix == '.ram':
                raw = path.read_bytes()
                assert len(raw) in (131072, 262144) and hashlib.sha256(raw).hexdigest() == expected
                entry = 'ram/' + expected + '.hex'
                data = (raw.hex() + '\n').encode()
                if entry in payload:
                    assert payload[entry] == data
                else:
                    payload[entry] = data
                file_entries[group][file] = entry
    for row in native['executions']:
        directory = args.native.parent / 'logs'
        native_logs[row['name']] = {
            'stderr': content(directory / (row['name'] + '.log'), row['stderrSha256'], '.log'),
            'stdout': content(directory / (row['name'] + '.stdout'), row['stdoutSha256'], '.log')}
    for file in args.update.parent.rglob('*'):
        if file.is_file():
            add('profile/' + file.relative_to(args.update.parent).as_posix(), file)
    bundle = json.loads((args.bundle / 'bundle.json').read_text())
    assert len(bundle['files']) == 1735 and bundle['ownedUpdateSha256'] == PROFILE_SHA256
    for file, expected in bundle['files'].items():
        assert sha(args.bundle / file) == expected, file
    inventory = {file.relative_to(args.bundle).as_posix(): sha(file) for file in args.bundle.rglob('*') if file.is_file()}
    assert inventory == {**bundle['files'], 'bundle.json': sha(args.bundle / 'bundle.json'), 'bundle.sha256': sha(args.bundle / 'bundle.sha256')}
    add('rebuild/bundle.json', args.bundle / 'bundle.json')
    receipt = args.native.parent.with_name(args.native.parent.name + '-bundle-execution.json')
    executed = json.loads(receipt.read_text())
    assert executed['passed'] and executed['pythonBytecodeDisabled'] and executed['reportSha256'] == sha(args.native)
    assert executed['bundleManifestSha256'] == sha(args.bundle / 'bundle.json')
    add('rebuild/execution.json', receipt)
    for name in ('configuration-report.json', 'generation-report.json', 'configuration.log'):
        add('rebuild/' + name, args.native.parent / name)
    add('source/engine/cpu/tcg/arm_slice.c', ROOT / 'engine/cpu/tcg/arm_slice.c')
    for name in ('engine/tests/cpu_checked_dll_client.c', 'engine/tests/core_checked_irq_bench.cpp',
        'core/test/core/mcu/CheckedSam3xSessionTest.cpp', 'engine/tests/fixtures/sam3x_core.S',
        'extension/src/mcu/checkedF411Editor.realCore.test.ts', 'extension/src/mcu/checkedMcuFirmware.ts'):
        add('source/' + name, ROOT / name)
    add('functional/unit-client.c', paths['functional'].parent / 'unit-client.c')
    sources = ('native_unit_tb_update.py', 'native_cpu_numeric_update.py', 'native_nvic_snapshot_update.py',
        'native_single_capture_update.py', 'native_checkpoint_update.py', 'native_owned_update.py', 'native_owned_bundle.py',
        'test_native_unit_tb_update.py', 'test_native_owned_bundle.py', 'verify_native_owned_build.py',
        'test_unit_tb_hint.py', 'test_unit_tb_guards.py', 'test_sam3x_session.py', 'accept_unit_tb_runtime.py',
        'test_io_admission_performance.py', 'build_current_irq_benchmark.py', 'build_avr_clock_editor.py',
        'prepare_development_arm_runtime.py', 'prepare_development_f411_bundle.py', 'test_development_arm_editor.py',
        'publish_unit_tb_runtime.py', 'verify_unit_tb_runtime_evidence.py', 'test_unit_tb_runtime_evidence.py')
    for name in sources:
        add('source/engine/integration/qemu-static/' + name, Path(__file__).with_name(name))
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'evidencia-texto.zip'
    with ZipFile(archive, 'x', ZIP_DEFLATED) as zipped:
        for name, data in sorted(payload.items()):
            zipped.writestr(name, data)
    save(args.output / 'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive),
        entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in sorted(payload.items())}, textEntries=len(payload),
        receiptPaths={name: str(path) for name, path in paths.items()}, fileEntries=file_entries, logEntries=log_entries,
        nativeLogs=native_logs, sourceUnits=722, nativeObjectReuse=False, providerSha256=native['providerSha256'],
        historicalSourceDifferences=historical_differences,
        profileSha256=PROFILE_SHA256, bundleManifestSha256=sha(args.bundle / 'bundle.json'), bundleFiles=1735,
        sdkBodiesPublished=False, binaryBodiesPublished=False, pcTelemetryPublished=False, fullAuditComplete=False,
        core=acceptance['core'], provider=acceptance['provider'], finalLayoutEpochs=28, measuredWindows=56))
    print(json.dumps(verify(args.output)))


if __name__ == '__main__':
    main()
