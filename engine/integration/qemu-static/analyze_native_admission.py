"""Check late admission evidence, including physical samples and rejected controls."""
import argparse
import json
from pathlib import Path
import re
import struct
import hashlib
import zipfile
from analyze_instrument_retention import load, sha, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('sources', 'matrix', 'baseline', 'retained', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    inputs = {}

    def bind(path):
        path = Path(path)
        inputs[str(path)] = sha(path)
        return path

    sources = load(args.sources / 'sources.json')
    with zipfile.ZipFile(args.sources / 'sources.zip') as archive:
        assert set(archive.namelist()) == {name.replace('\\', '/') for name in sources}
        for name, digest in sources.items():
            assert hashlib.sha256(archive.read(name.replace('\\', '/'))).hexdigest() == digest
    for name, digest in sources.items():
        assert sha(name) == digest, name
    bind(args.sources / 'sources.json')
    bind(args.sources / 'sources.zip')
    report = load(bind(args.matrix / 'report.json'))
    assert report['passed'] and report['full_matrix'] and report['sources_unchanged'] and report['binaries_unchanged']
    assert len(report['runs']) == 14 and all(row['passed'] for row in report['runs'])
    assert {row['label'] for row in report['runs']} == {
        f'{clock}-{factor:g}-{dynamic}' for clock in ('legacy', 'rational')
        for factor, dynamic in [(f, 0) for f in (1, 1.5, 2, 2.5, 3, 0)] + [(1, 1)]}
    for name, digest in report['binaries'].items():
        assert sha(bind(name)) == digest
    analog_rows = 0
    for row in report['runs']:
        label = row['label']
        log = text(bind(args.matrix / (label + '.stdout.log')))
        stderr = text(bind(args.matrix / (label + '.stderr.log')))
        assert 'FALHOU:' not in log + stderr
        assert stderr.count('fibra criada') == stderr.count('fibra finalizada') == stderr.count('main thread joined') == 1
        hold = re.search(r'CAPTURE_ADMISSION_HOLD core=(\d+) guest=(\d+) grant=(\d+) issued=(\d+)', log)
        assert hold
        now, guest, grant, issued = map(int, hold.groups())
        assert max(guest, grant, issued) <= now
        folder = args.matrix / label
        for name, digest in row['files'].items():
            assert sha(bind(folder / name)) == digest
        data = (folder / 'analog.bin').read_bytes()
        assert data and len(data) % 40 == 0
        first = None
        for index, values in enumerate(struct.iter_unpack('<Q4d', data)):
            if first is None:
                first = values[0]
            assert values[0] == first + index * 125
            assert all(abs(v - 3.3) < 1e-5 for v in values[1:])
            analog_rows += 1
        final_core = int(re.search(r'finalCore=(\d+)', log)[1])
        assert first >= row['registered'] and 0 <= final_core - values[0] < 125
        digital = (folder / 'logic.bin').read_bytes()
        assert digital == (folder / 'logic-slow.bin').read_bytes() and len(digital) == 2047 * 16
        for index, values in enumerate(struct.iter_unpack('<Q8B', digital)):
            assert values == (row['first'] + index * 125, 1, 1, 1, 1, 1, 1, 1, 1)
        assert values[0] == row['final']
    mixed_holds = 0
    for mode in ('baseline', 'retained'):
        mixed = load(bind(getattr(args, mode)))
        assert mixed['passed'] and not mixed['onlyOne'] and mixed['nativeCaptureMode'] == mode
        assert len(mixed['runs']) == 14
        for name, digest in mixed['sourceBindings'].items():
            assert sha(name) == digest
        assert sha(bind(mixed['sourceArchive'])) == mixed['sourceArchiveSha256']
        for name, digest in mixed['binaries'].items():
            assert sha(bind(name)) == digest
        for row in mixed['runs']:
            assert row['passed'] and row['fiberLifecycleConfirmed'] and row['clockConfirmed']
            assert len(row['samples']) == 8
            for index, sample in enumerate(row['samples'], 1):
                assert sample == dict(t=index*100_000_000+5_000_001, count=index,
                                     comb=1, scan=index*100_000_000, plc=int(index>=6),
                                     ack=int(index>=6), mcu=int(index>=6))
            for kind, digest in (
                    ('analog', 'e8c1525a644edb59f9345d55a07b314dc219fc534044b47cf667915d343b7623'),
                    ('logic', '907430ba468e6f3003ea0a57cfe6b29b2d21d506ff297bf743c8443ead713ede')):
                assert row['nativeTraces'][kind] == dict(rows=8051, first=0, last=805_000_000, sha256=digest)
            for name, digest in row['captureFiles'].items():
                assert sha(bind(name)) == digest
                if name.endswith('logic-slow.bin'):
                    assert digest == row['nativeTraces']['logic']['sha256']
            assert len(row['nativeHolds']) == (7 if mode == 'retained' else 0)
            mixed_holds += len(row['nativeHolds'])
    result = dict(passed=True, cases=14, mixed_cases=28, mixed_holds=mixed_holds, digital_rows_per_reader=14*2047,
                  analog_rows=analog_rows, source_count=len(sources), inputs=inputs,
                  scope='Late live ARM/VNEXT_B native capture at 125 ns; not sustained-rate or full LQEMU acceptance')
    args.output.write_text(json.dumps(result, indent=2))
    print(json.dumps({key: value for key, value in result.items() if key != 'inputs'}, indent=2))


if __name__ == '__main__':
    main()
