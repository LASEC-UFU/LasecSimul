# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish only selected text from three immutable, sequential cadence campaigns."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import zipfile


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    for name in ('baseline', 'profile', 'production', 'output'):
        parser.add_argument('--' + name, required=True, type=Path)
    args = parser.parse_args()
    payloads, summaries = {}, {}
    for name, expected in (('baseline', 12), ('profile', 2), ('production', 12)):
        root = getattr(args, name)
        report = json.loads((root / 'report.json').read_text(encoding='utf-8'))
        assert report['passed'] and report['realCoreEntrypoint']
        assert len(report['results']) == expected
        snapshot = root / 'source/benchmark-fpga-cadence.cjs'
        for file, recorded in report['inputs'].items():
            original = Path(file)
            candidate = snapshot if original.name == snapshot.name else original
            assert sha(candidate.read_bytes()) == recorded, (name, file)
        rows = []
        for row in report['results']:
            assert row['passed'] and len(row['windows']) == 3
            assert bool(row.get('profiling', False)) == (name == 'profile')
            if name == 'production':
                assert row['productionPoll']
            rates = [window['achievedRate'] for window in row['windows']]
            assert min(rates) > 0
            rows.append({key: row[key] for key in ('rate', 'audioEnabled', 'rows', 'reads', 'maxUnread')}
                        | {'median': statistics.median(rates), 'min': min(rates), 'max': max(rates)})
            case = ('audio-' if row['audioEnabled'] else 'fpga-') + str(row['rate'])
            for basename in ('cadence.vhd', 'core.log'):
                payloads[f'{name}/{case}/{basename}'] = (root / case / basename).read_bytes()
        for basename in ('report.json', 'runs.json', 'source/benchmark-fpga-cadence.cjs'):
            payloads[f'{name}/{basename}'] = (root / basename).read_bytes()
        summaries[name] = rows
    repo = Path(__file__).resolve().parents[3]
    payloads['source/publish_fpga_cadence.py'] = Path(__file__).read_bytes()
    payloads['source/audio-live-timing.cjs'] = (repo / 'extension/test/e2e/audio-live-timing.cjs').read_bytes()
    args.output.mkdir(parents=True, exist_ok=False)
    for name, data in payloads.items():
        assert b'\0' not in data, name
        data.decode('utf-8')
    archive = args.output / 'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as target:
        for name, data in sorted(payloads.items()):
            target.writestr(name, data)
    manifest = {'version': 1, 'passed': True, 'entries': {name: sha(data) for name, data in sorted(payloads.items())},
                'archiveSha256': sha(archive.read_bytes()), 'campaigns': summaries,
                'sourceVersions': 'Each report binds its own executed source snapshot; baseline and profile predate the final CLI options.',
                'limits': ['One process per case, three short consecutive windows; no independent repetitions or causal speedup estimate.',
                           'Real Core/VPI and RTL, synthetic FPGA forwarding circuit; no MCU/PLC, browser, speaker, long soak or full-system acceptance.',
                           'Production poll reuses the compiled interval function, not the full extension audio flow.',
                           'Profiling is a separate free-rate run; counters have their existing reset semantics and are not disjoint wall-time attribution.',
                           'No new compilation or change to installed runtime; external GHDL on PATH.']}
    (args.output / 'manifesto.json').write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    print(json.dumps({'passed': True, 'entries': len(payloads), 'sha256': manifest['archiveSha256']}))


if __name__ == '__main__':
    main()
