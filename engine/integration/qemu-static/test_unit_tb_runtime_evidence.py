"""Reject changed CPU state after refreshing the transitive receipt graph.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from native_packet_sdk import sha, save
from verify_unit_tb_runtime_evidence import verify


def encoded(value):
    return (json.dumps(value, indent=2) + '\n').encode()


def refresh(payload, manifest):
    targets = {file: 'reports/' + name + '.json' for name, file in manifest['receiptPaths'].items()}
    for _ in range(len(targets) + 1):
        changed = False
        for entry in targets.values():
            report = json.loads(payload[entry])
            modified = False
            for group in ('inputs', 'protected', 'artifacts'):
                for file, expected in report.get(group, {}).items():
                    if file not in targets:
                        continue
                    actual = hashlib.sha256(payload[targets[file]]).hexdigest()
                    if actual != expected:
                        report[group][file] = actual
                        modified = True
            if modified:
                payload[entry] = encoded(report)
                changed = True
        if not changed:
            break
    else:
        raise AssertionError('receipt graph did not converge')
    for files in manifest['fileEntries'].values():
        for file in files:
            if file in targets:
                files[file] = targets[file]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--evidence', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    assert verify(args.evidence)['passed']
    original = json.loads((args.evidence / 'manifesto.json').read_text())
    with ZipFile(args.evidence / original['archive']) as zipped:
        accepted = {name: zipped.read(name) for name in zipped.namelist()}
    args.output.mkdir(parents=True, exist_ok=False)
    controls = []
    for field in ('regs', 'clock'):
        payload = dict(accepted)
        manifest = json.loads(json.dumps(original))
        report = json.loads(payload['reports/functional.json'])
        case = next(case for case in report['cases'] if case['kind'] == 'loop')
        row = next(row for row in report['commands'] if row['name'] == case['name'])
        state_path = row['command'][-2]
        original_entry = manifest['fileEntries']['functional'][state_path]
        state = json.loads(payload[original_entry])
        if field == 'regs':
            state['regs'][0] ^= 1
        else:
            state['clock']['phase'] = 0
        # JSON artifacts are deduplicated. Change only the candidate's entry.
        entry = 'control/' + field + '.json'
        payload[entry] = encoded(state)
        manifest['fileEntries']['functional'][state_path] = entry
        report['artifacts'][state_path] = hashlib.sha256(payload[entry]).hexdigest()
        payload['reports/functional.json'] = encoded(report)
        refresh(payload, manifest)
        directory = args.output / field
        directory.mkdir()
        archive = directory / original['archive']
        with ZipFile(archive, 'x', ZIP_DEFLATED) as zipped:
            for name, data in sorted(payload.items()):
                zipped.writestr(name, data)
        manifest.update(archiveSha256=sha(archive), textEntries=len(payload),
            entrySha256={name: hashlib.sha256(data).hexdigest() for name, data in payload.items()})
        save(directory / 'manifesto.json', manifest)
        try:
            verify(directory)
        except AssertionError:
            controls.append(dict(field=field, rejected=True, archiveHashesRefreshed=True,
                transitiveReceiptHashesRefreshed=True, archiveSha256=sha(archive)))
        else:
            raise AssertionError('altered state accepted: ' + field)
    save(args.output / 'report.json', dict(passed=True, negativeControls=2, controls=controls,
        inputs={str((args.evidence / 'manifesto.json').resolve()): sha(args.evidence / 'manifesto.json'),
                str(Path(__file__).resolve()): sha(__file__),
                str(Path(__file__).with_name('verify_unit_tb_runtime_evidence.py').resolve()):
                    sha(Path(__file__).with_name('verify_unit_tb_runtime_evidence.py'))}))
    print(json.dumps(dict(passed=True, negativeControls=2)))


if __name__ == '__main__':
    main()
