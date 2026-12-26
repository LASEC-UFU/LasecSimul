"""Reject altered CPU registers/clocks with internally refreshed evidence hashes.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from publish_unit_tb_hint import verify, sha, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--evidence', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    assert verify(args.evidence)['passed']
    original = json.loads((args.evidence / 'manifesto.json').read_text())
    with ZipFile(args.evidence / original['archive']) as archive:
        accepted = {name: archive.read(name) for name in archive.namelist()}
    args.output.mkdir(parents=True, exist_ok=False)
    controls = []
    for field in ('regs', 'clock'):
        payload = dict(accepted)
        report = json.loads(payload['reports/functional.json'])
        name = next(case['name'] for case in report['cases'] if case['kind'] == 'loop')
        row = next(command for command in report['commands'] if command['name'] == name)
        state_path = row['command'][-2]
        entry = original['fileEntries']['functional'][state_path]
        state = json.loads(payload[entry])
        if field == 'regs':
            state['regs'][0] ^= 1
        else:
            state['clock']['phase'] = 0
        payload[entry] = (json.dumps(state, indent=2) + '\n').encode()
        import hashlib
        report['artifacts'][state_path] = hashlib.sha256(payload[entry]).hexdigest()
        payload['reports/functional.json'] = (json.dumps(report, indent=2) + '\n').encode()
        directory = args.output / field
        directory.mkdir()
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
                stateAndReportConsistent=True, archiveSha256=sha(archive)))
        else:
            raise AssertionError('altered state accepted: ' + field)
    save(args.output / 'report.json', dict(passed=True, negativeControls=2, controls=controls,
        inputs={str((args.evidence / 'manifesto.json').resolve()): sha(args.evidence / 'manifesto.json'),
                str(Path(__file__).resolve()): sha(__file__),
                str(Path(__file__).with_name('publish_unit_tb_hint.py').resolve()):
                    sha(Path(__file__).with_name('publish_unit_tb_hint.py'))}))
    print(json.dumps(dict(passed=True, negativeControls=2)))


if __name__ == '__main__':
    main()
