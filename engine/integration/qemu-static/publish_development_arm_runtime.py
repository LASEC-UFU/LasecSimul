"""Publish text evidence for the local official Main/F411 development bundle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from test_service_api import ROOT, sha, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('runtime', 'main', 'editor', 'bundle', 'relocated-editor')
    for name in (*names, 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    paths = {name: getattr(args, name.replace('-', '_')).resolve() for name in names}
    reports = {name: json.loads(file.read_text(encoding='utf-8')) for name, file in paths.items()}
    assert all(report['passed'] for report in reports.values())
    runtime, core, editor, bundle, relocated = (reports[name] for name in names)
    assert core['productionMain'] and core['developmentCacheUsed'] and not core['cleanBuild']
    assert runtime['smokePassed'] and runtime['sdkPathRemoved'] and runtime['runtimeFiles'] == 1
    assert bundle['runtimeFiles'] == 2 and bundle['relocatedEditorValidationPending']
    assert editor['core'] == core['core'] and editor['provider'] == runtime['provider']
    assert relocated['core'] == bundle['core'] and relocated['provider'] == bundle['provider']
    assert editor['histories'] == relocated['histories']
    for name, report in reports.items():
        for group in ('inputs', 'protected', 'artifacts'):
            for file, digest in report.get(group, {}).items():
                assert sha(file) == digest, (name, file)
    # Resolve the receipt graph, including the source-to-relocated validation.
    for child, parents in (('editor', ('main', 'runtime')), ('bundle', ('main', 'runtime', 'editor')),
                           ('relocated-editor', ('bundle',))):
        for parent in parents:
            assert reports[child]['inputs'][str(paths[parent])] == sha(paths[parent])
    assert sha(core['core']) == sha(bundle['core'])
    assert sha(runtime['provider']) == sha(bundle['provider']) == runtime['providerSha256']
    payload = {}

    def add(name, file, digest=None):
        data = Path(file).read_bytes()
        data.decode('utf-8')
        assert b'\0' not in data and name not in payload
        if digest:
            assert hashlib.sha256(data).hexdigest() == digest, file
        payload[name] = data

    for name, file in paths.items():
        add('reports/' + name + '.json', file)
        report = reports[name]
        for row in report['commands']:
            log = Path(row['log'])
            if not log.is_absolute():
                log = file.parent / log
            add(name + '/logs/' + log.name, log, row['logSha256'])
        for file, digest in report['artifacts'].items():
            path = Path(file)
            if path.name.startswith('history-') and path.suffix == '.json':
                add(name + '/histories/' + path.name, path, digest)
    for name in ('runtime', 'bundle'):
        path = Path(reports[name]['runtimeManifest'])
        add(name + '/runtime.json', path, reports[name]['artifacts'][str(path)])
    for file, digest in relocated['inputs'].items():
        path = Path(file)
        if path.name.startswith('history-') and path.suffix == '.json':
            add('reference/' + path.name, path, digest)
    sources = [Path(__file__), *[ROOT / 'engine/integration/qemu-static' / name for name in (
        'prepare_development_arm_runtime.py', 'prepare_development_f411_bundle.py',
        'test_development_arm_editor.py', 'verify_development_arm_evidence.py',
        'build_avr_clock_editor.py', 'test_service_api.py')],
        ROOT / 'extension/src/mcu/checkedF411Editor.realCore.test.ts',
        ROOT / 'extension/src/mcu/checkedMcuFirmware.ts']
    for file in sources:
        add('source/' + file.relative_to(ROOT).as_posix(), file)
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'evidencia-texto.zip'
    with ZipFile(archive, 'x', ZIP_DEFLATED) as output:
        for name, data in sorted(payload.items()):
            output.writestr(name, data)
    save(args.output / 'manifesto.json', dict(
        passed=True, archive=archive.name, archiveSha256=sha(archive), textEntries=len(payload),
        entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in sorted(payload.items())},
        receiptPaths={name: str(path) for name, path in paths.items()},
        core=bundle['core'], provider=bundle['provider'], coreSha256=sha(bundle['core']),
        providerSha256=runtime['providerSha256'], finalLayoutEpochs=28,
        requestedRates=['0', '1', '1.5', '2', '2.5', '3', 'switch'],
        baselineHistoriesEqual=True, sdkPathRequired=False, globalSettingsChanged=False,
        compilerJobs=1, developmentCacheUsed=True, cleanBuild=False, vscodeSurfaceMocked=True,
        compiledTestsReused=True, throughputMeasured=False, distributionLicenseApproval=False,
        binaryBodiesPublished=False, pcTelemetryPublished=False, fullAuditComplete=False))
    from verify_development_arm_evidence import verify
    verify(args.output)
    print(json.dumps(dict(passed=True, textEntries=len(payload), archiveSha256=sha(archive))))


if __name__ == '__main__':
    main()
