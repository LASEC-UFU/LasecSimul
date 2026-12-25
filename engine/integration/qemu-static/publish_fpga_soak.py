# SPDX-License-Identifier: GPL-3.0-or-later
"""Publish cadence and aggregate simulation-process resources; raw samples stay private."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import zipfile


def sha(data): return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--campaign', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--journal-control', type=Path, required=True)
    args = parser.parse_args(); repo = Path(__file__).resolve().parents[3]
    report = json.loads((args.campaign / 'report.json').read_text(encoding='utf-8'))
    assert report['passed'] and len(report['results']) == 2
    bindings = []
    for file, digest in report['inputs'].items():
        candidate = Path(file)
        if sha(candidate.read_bytes()) != digest:
            assert candidate.name in ('benchmark-fpga-cadence.cjs', 'monitor_simulation_processes.py'), file
            candidate = args.campaign / 'source' / candidate.name
            bindings.append(dict(original=file, executedSnapshot=str(candidate), sha256=digest))
        assert sha(candidate.read_bytes()) == digest, file
    payloads, rows, resource_receipts = {}, [], {}
    for row in report['results']:
        assert row['passed'] and row['soak'] and row['audioEnabled'] and len(row['windows']) == 60
        name = 'audio-' + str(row['rate']); resources_file = args.campaign / name / row['resourcesFile']
        resources = json.loads(resources_file.read_text(encoding='utf-8')); assert resources['passed']
        resource_receipts[name] = sha(resources_file.read_bytes())
        samples = [sample for sample in resources['samples'] if sample['elapsedSeconds'] >= row['warmupMs'] / 1000]
        assert len(samples) >= 55
        identities = [{(process['pid'], process['creationTicks'], process['role']) for process in sample['processes']} for sample in samples]
        assert all(identity == identities[0] for identity in identities), 'Process restarted during sampling'
        summaries = {}
        for role in ('core', 'ghdl'):
            values = [(sample['elapsedSeconds'], [process for process in sample['processes'] if process['role'] == role]) for sample in samples]
            assert all(len(processes) == 1 for _, processes in values)
            points = [(elapsed, processes[0]) for elapsed, processes in values]
            first_time, first = points[0]; last_time, last = points[-1]
            summaries[role] = dict(samples=len(points), elapsedSeconds=last_time - first_time,
                firstWorkingSetBytes=first['workingSetBytes'], lastWorkingSetBytes=last['workingSetBytes'],
                peakWorkingSetBytes=max(process['workingSetBytes'] for _, process in points),
                workingSetDeltaBytes=last['workingSetBytes'] - first['workingSetBytes'],
                firstPrivateBytes=first['privateBytes'], lastPrivateBytes=last['privateBytes'],
                peakPrivateBytes=max(process['privateBytes'] for _, process in points),
                privateDeltaBytes=last['privateBytes'] - first['privateBytes'],
                cpuSeconds=(last['cpuNs'] - first['cpuNs']) / 1e9,
                cpuCoreEquivalent=(last['cpuNs'] - first['cpuNs']) / 1e9 / (last_time - first_time))
            quarters = [points[i * len(points) // 4:(i + 1) * len(points) // 4] for i in range(4)]
            summaries[role]['privateQuarterMedianBytes'] = [statistics.median(process['privateBytes'] for _, process in quarter) for quarter in quarters]
            summaries[role]['workingSetQuarterMedianBytes'] = [statistics.median(process['workingSetBytes'] for _, process in quarter) for quarter in quarters]
        start, end = row['windows'][0]['start'], row['windows'][-1]['end']
        virtual_ms = (end['simulatedNs'] - start['simulatedNs']) / 1e6
        shortest = end['wallBeforeMs'] - start['wallAfterMs']; longest = end['wallAfterMs'] - start['wallBeforeMs']
        assert shortest > 0 and longest >= shortest
        rates = [window['achievedRate'] for window in row['windows']]
        rows.append(dict(rate=row['rate'], rows=row['rows'], windows=len(rates), wallSeconds=(shortest + longest) / 2000,
                         virtualSeconds=virtual_ms / 1000, weightedRate=virtual_ms / ((shortest + longest) / 2),
                         lowerBound=virtual_ms / longest, upperBound=virtual_ms / shortest,
                         minWindowRate=min(rates), medianWindowRate=statistics.median(rates), maxWindowRate=max(rates),
                         firstTenMedianRate=statistics.median(rates[:10]),lastTenMedianRate=statistics.median(rates[-10:]),
                         maxUnread=row['maxUnread'], audioSha256=row['audioSha256'], resources=summaries))
        payloads[name + '/core.log'] = (args.campaign / name / 'core.log').read_bytes()
        payloads[name + '/cadence.vhd'] = (args.campaign / name / 'cadence.vhd').read_bytes()
    payloads['campaign/report.json'] = (args.campaign / 'report.json').read_bytes()
    payloads['campaign/runs.json'] = (args.campaign / 'runs.json').read_bytes()
    for name in ('benchmark-fpga-cadence.cjs', 'monitor_simulation_processes.py'):
        payloads['campaign/executed-source/' + name] = (args.campaign / 'source' / name).read_bytes()
    control = json.loads((args.journal_control / 'report.json').read_text(encoding='utf-8'))
    assert control['passed'] and control['observation']['beforeFinalReport']
    for file, digest in control['inputs'].items(): assert sha(Path(file).read_bytes()) == digest, file
    journal = args.journal_control / 'probe/audio-0/resources/samples.jsonl'
    raw = journal.read_bytes(); observation = control['observation']
    assert sha(raw) == control['finalJournalSha256'] and sha(raw[:observation['bytes']]) == observation['prefixSha256']
    payloads['journal-control/report.json'] = (args.journal_control / 'report.json').read_bytes()
    payloads['journal-control/mid-run-journal.json'] = (args.journal_control / 'mid-run-journal.json').read_bytes()
    own = ('extension/test/e2e/benchmark-fpga-cadence.cjs', 'extension/test/e2e/audio-live-timing.cjs',
           'engine/integration/qemu-static/monitor_simulation_processes.py', 'engine/integration/qemu-static/publish_fpga_soak.py',
           'engine/integration/qemu-static/verify_monitor_journal.py')
    for name in own: payloads['source/' + name] = (repo / name).read_bytes()
    summary = dict(passed=True, rows=rows, resourceSampleSha256=resource_receipts,
                   scope='Two 120-second actual-main FPGA/audio cases. Core/GHDL resource aggregates only; raw samples remain private.',
                   historicalSourceBindings=bindings,journalControl=control['observation'],
                   limits=['No MCU/PLC, browser or playback in this fixture; no whole-application or seven-platform acceptance.',
                           'One process per case, no independent repeats; 120 seconds is not a long soak or proof against memory leaks.',
                           'Resource samples every approximately two seconds, excluding first five seconds; extrema are sampled, not instantaneous.',
                           'CPU expressed as CPU-seconds per wall-second for each process, not percentage of the whole PC.',
                           'Consumer Node memory/CPU, thermal sensors and host health are not measured by this campaign.',
                           'The 120-second campaign used the initial buffered sampler; the subsequent short control verifies the journal version before final report creation, not recovery after power loss.',
                           'No build or installed-runtime replacement; uses the accepted private Core/VPI pair.'])
    payloads['summary.json'] = (json.dumps(summary, indent=2, ensure_ascii=False) + '\n').encode()
    args.output.mkdir(parents=True, exist_ok=False)
    for name, data in payloads.items():
        assert b'\0' not in data, name
        data.decode('utf-8')
    archive = args.output / 'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as target:
        for name, data in sorted(payloads.items()): target.writestr(name, data)
    manifest = dict(passed=True, entries={name: sha(data) for name, data in sorted(payloads.items())}, archiveSha256=sha(archive.read_bytes()), summary=summary)
    (args.output / 'manifesto.json').write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    print(json.dumps(dict(passed=True, entries=len(payloads), sha256=manifest['archiveSha256'], rows=rows)))


if __name__ == '__main__': main()
