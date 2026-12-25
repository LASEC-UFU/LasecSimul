# SPDX-License-Identifier: GPL-3.0-or-later
"""Seal selected own-source/text evidence for the bounded-poll promotion."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import zipfile


def sha(data): return hashlib.sha256(data).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    names = ('direct', 'experiment', 'assembly', 'cadence', 'mixed', 'compat', 'ipc', 'normal')
    for name in (*names, 'output'): p.add_argument('--' + name, type=Path, required=True)
    args = p.parse_args(); repo = Path(__file__).resolve().parents[3]
    payloads, reports, bindings = {}, {}, []
    original_snapshots = {repo / 'core/src/fpga/GhdlArenaBridge.cpp': args.experiment / 'source/GhdlArenaBridge.cpp',
                          repo / 'fpga/ghdl-vpi/lasecsimul_vpi.c': args.experiment / 'source/lasecsimul_vpi.c'}
    for name in names:
        root = getattr(args, name); report = json.loads((root / 'report.json').read_text(encoding='utf-8'))
        assert report['passed']; reports[name] = report
        for group in ('inputs', 'protected', 'artifacts'):
            for file, digest in report.get(group, {}).items():
                candidate = Path(file)
                if candidate.name == 'benchmark-fpga-cadence.cjs' and name in ('direct', 'cadence'):
                    candidate = root / 'source/benchmark-fpga-cadence.cjs'
                if sha(candidate.read_bytes()) != digest:
                    assert candidate in original_snapshots, (name, group, file)
                    candidate = original_snapshots[candidate]
                    assert sha(candidate.read_bytes()) == digest, (name, file)
                    bindings.append(dict(campaign=name, group=group, original=file, executedSnapshot=str(candidate), sha256=digest))
        payloads[name + '/report.json'] = (root / 'report.json').read_bytes()
        for basename in ('runs.json', 'commands.json'):
            if (root / basename).is_file(): payloads[name + '/' + basename] = (root / basename).read_bytes()
        # Compiler/configuration logs stay private; their receipts remain in reports.
        for log in root.glob('*.log'):
            if log.name.startswith(('compile-', 'link-', 'build-', 'vpi-')) or log.name in ('build.log', 'configure.log'): continue
            payloads[name + '/' + log.name] = log.read_bytes()
        if name in ('direct', 'cadence', 'ipc'):
            for log in root.glob('*/core.log'): payloads[name + '/' + log.relative_to(root).as_posix()] = log.read_bytes()
        for directory in ('source', 'own-sources', 'feature-source'):
            for file in (root / directory).rglob('*'):
                if file.is_file() and file.suffix in ('.c', '.cpp', '.h', '.hpp', '.py', '.cjs', '.js'):
                    payloads[name + '/' + file.relative_to(root).as_posix()] = file.read_bytes()
    assert len(reports['experiment']['rows']) == 28 and reports['experiment']['negativeControls'] == 4
    assert len(reports['cadence']['results']) == 12 and len(reports['mixed']['rows']) == 14
    assert len(reports['ipc']['rows']) == 7 and reports['compat']['legacyVpiExactReplies']
    assert reports['direct']['results'][0]['directAudio']
    previous = repo / 'docs/auditoria/execucao/r09-fpga-notifications'
    manifest = json.loads((previous / 'manifesto.json').read_text(encoding='utf-8'))
    archive = previous / 'evidencia-texto.zip'
    assert sha(archive.read_bytes()) == manifest['archiveSha256']
    with zipfile.ZipFile(archive) as source:
        reference = source.read('mixed-matrix/report.json')
    baseline = json.loads(reference)
    assert all(row['audioTraces'] == baseline['rows'][0]['audioTraces'] for row in reports['mixed']['rows'])
    payloads['reference/mixed-matrix-report.json'] = reference
    promoted = ('core/src/fpga/GhdlArenaBridge.cpp', 'fpga/ghdl-vpi/lasecsimul_vpi.c')
    for name in promoted:
        data = (repo / name).read_bytes()
        assert data == (Path(reports['assembly']['sourceRoot']) / name).read_bytes()
        payloads['after/' + name] = data
    own = ('engine/integration/qemu-static/experiment_fpga_bounded_poll.py',
           'engine/integration/qemu-static/assemble_fpga_bounded_candidate.py',
           'engine/integration/qemu-static/test_checked_three_engine_speed.py',
           'engine/integration/qemu-static/publish_fpga_bounded_poll.py',
           'extension/test/e2e/benchmark-fpga-cadence.cjs')
    for name in own: payloads['after/' + name] = (repo / name).read_bytes()
    paired = [next(row['wallSeconds'] for row in reports['experiment']['rows'] if row['round'] == i and row['core'] == row['vpi'] == 'event') /
              next(row['wallSeconds'] for row in reports['experiment']['rows'] if row['round'] == i and row['core'] == row['vpi'] == 'bounded') for i in range(7)]
    for name, data in payloads.items():
        assert b'\0' not in data, name
        data.decode('utf-8')
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as target:
        for name, data in sorted(payloads.items()): target.writestr(name, data)
    result = dict(passed=True, archiveSha256=sha(archive.read_bytes()), entries={name: sha(data) for name, data in sorted(payloads.items())},
                  historicalSourceBindings=bindings, promotedSourceFiles=list(promoted), installedBinariesReplaced=False,
                  roundtripPairedRatios=paired, medianRoundtripPairedRatio=statistics.median(paired),
                  cadence=[dict(rate=row['rate'], audio=row['audioEnabled'], median=statistics.median(w['achievedRate'] for w in row['windows']),
                                minimum=min(w['achievedRate'] for w in row['windows']), maximum=max(w['achievedRate'] for w in row['windows'])) for row in reports['cadence']['results']],
                  mixedFullHistoryReferenceSha256=sha(reference), mixedCases=14, ipcCases=7,
                  limits=['Short actual-main cadence windows, one process per requested factor; no full-system throughput or long-soak acceptance.',
                          'Roundtrip CPU measurements have coarse process-time resolution and exclude the GHDL child; no energy/temperature claim.',
                          'Private candidate assembled from 84 accepted objects and one recompiled bridge; no clean Core build.',
                          'Runtime-pair feature receipts bind selected source and binary bytes, not full provenance, licensing or deployment.',
                          'No IRQ100k speedup, historical 1.714 causality, GUI/playback, physical fidelity or seven-platform completion claim.'])
    (args.output / 'manifesto.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    print(json.dumps(dict(passed=True, entries=len(payloads), sha256=result['archiveSha256'], paired=result['medianRoundtripPairedRatio'])))


if __name__ == '__main__': main()
