"""Reject self-consistent altered histories even after refreshing archive hashes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from verify_development_arm_evidence import verify
from test_service_api import sha, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--evidence', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    assert verify(args.evidence)['passed']
    original = json.loads((args.evidence / 'manifesto.json').read_text())
    with ZipFile(args.evidence / original['archive']) as zipped:
        original_payload = {name: zipped.read(name) for name in zipped.namelist()}
    args.output.mkdir(parents=True, exist_ok=False)
    controls = []
    for field, value in (('analogSha256', '0' * 64), ('rows', 600)):
        directory = args.output / field
        directory.mkdir()
        payload = dict(original_payload)
        history_name = 'relocated-editor/histories/history-0.json'
        history = json.loads(payload[history_name])
        history['histories'][0][field] = value
        payload[history_name] = (json.dumps(history, indent=2) + '\n').encode()
        report_name = 'reports/relocated-editor.json'
        report = json.loads(payload[report_name])
        report['histories'][0] = history
        artifact = next(file for file in report['artifacts'] if Path(file).name == 'history-0.json')
        report['artifacts'][artifact] = hashlib.sha256(payload[history_name]).hexdigest()
        payload[report_name] = (json.dumps(report, indent=2) + '\n').encode()
        archive = directory / original['archive']
        with ZipFile(archive, 'x', ZIP_DEFLATED) as zipped:
            for name, data in sorted(payload.items()):
                zipped.writestr(name, data)
        manifest = dict(original, archiveSha256=sha(archive),
            entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in payload.items()})
        save(directory / 'manifesto.json', manifest)
        try:
            verify(directory)
        except AssertionError:
            controls.append(dict(field=field, rejected=True, archiveHashesRefreshed=True,
                historyAndReportConsistent=True, archiveSha256=sha(archive)))
        else:
            raise AssertionError('altered history accepted: ' + field)
    save(args.output / 'report.json', dict(passed=True, negativeControls=len(controls), controls=controls,
        inputs={str((args.evidence / 'manifesto.json').resolve()): sha(args.evidence / 'manifesto.json'),
                str(Path(__file__).resolve()): sha(__file__),
                str(Path(__file__).with_name('verify_development_arm_evidence.py').resolve()):
                    sha(Path(__file__).with_name('verify_development_arm_evidence.py'))}))
    print(json.dumps(dict(passed=True, negativeControls=len(controls))))


if __name__ == '__main__':
    main()
