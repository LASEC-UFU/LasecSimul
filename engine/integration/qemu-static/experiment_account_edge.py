"""Isolate reuse of the accounted clock edge without changing production.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import zipfile
from test_service_api import ROOT, sha, save, vc_environment
from compare_irq_mmio_trace import parse_trace, compare, fixture_oracle, controls


def candidate(text):
    start = text.index('void CheckedCpuScheduler::account(')
    end = text.index('void CheckedCpuScheduler::complete()', start)
    body = text[start:end]
    assert body.count('edgeNs(0)') == 7
    body = body.replace('edgeNs(0)', 'position')
    anchor = 'm_clock=next;m_result.cycles+=elapsed;m_result.instructions+=instructions;'
    assert body.count(anchor) == 1
    body = body.replace(anchor, anchor+'\n    uint64_t position=edgeNs(0);')
    anchor = 'm_clock=own;++m_result.rejoins;'
    assert body.count(anchor) == 1
    body = body.replace(anchor, anchor+'position=edgeNs(0);')
    return text[:start]+body+text[end:]


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('baseline', 'trace', 'output', 'evidence-output'):
        p.add_argument('--'+name, type=Path, required=True)
    a = p.parse_args()
    out = a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    reference = a.baseline.resolve()/'report.json'
    base = json.loads(reference.read_text())
    assert base['passed'] and base['comparison'] == 'service-empty-pump' and not base['smoke']
    trace_report = a.trace.resolve()/'report.json'
    trace = json.loads(trace_report.read_text())
    assert trace['passed'] and trace['completeAcceptedMmioStreamCompared']
    protected = {str(f): sha(f) for f in (reference, trace_report)}
    for group in ('protected', 'artifacts'):
        for name, digest in base[group].items():
            assert sha(name) == digest, name
            protected[name] = digest
    original = ROOT/'core/src/mcu/lqemu/CheckedCpuScheduler.cpp'
    bench = ROOT/'engine/tests/core_checked_irq_bench.cpp'
    trace_cpp = a.trace.resolve()/'McuComponentCheckedTrace.cpp'
    assert sha(trace_cpp) == trace['inputs'][str(trace_cpp)]
    assert sha(original) == base['inputs'][str(original)]
    assert sha(bench) == base['inputs'][str(bench)]
    inputs = {str(f): sha(f) for f in (original, bench, trace_cpp, Path(__file__).resolve(),
        Path(__file__).with_name('compare_irq_mmio_trace.py'), Path(__file__).with_name('test_service_api.py'))}
    snapshots = out/'source'
    snapshots.mkdir()
    for name in inputs:
        shutil.copy2(name, snapshots/Path(name).name)
    changed = out/'candidate.cpp'
    changed.write_bytes(candidate(original.read_text(encoding='utf-8')).encode('utf-8'))
    inputs[str(changed)] = sha(changed)
    commands, artifacts, rows = [], {}, []
    env = vc_environment()
    for name in list(env):
        if name.startswith(('LQEMU_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')):
            env.pop(name)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    settings = {k: v for k, v in env.items() if k.startswith('LASECSIMUL_LQEMU_')}

    def run(name, command, expected=0):
        command = list(map(str, command))
        log = out/(name+'.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=command, returncode=result.returncode, expected=expected,
            environment=settings, log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        text = log.read_text(encoding='utf-8', errors='replace')
        assert result.returncode == expected, (name, text[-3000:])
        return text

    template = next(c['command'] for c in base['commands'] if c['name'] == 'msvc-benchmark-build')
    cc = template[0]
    inputs[cc] = sha(cc)
    flags = ['/nologo', '/std:c++20', '/EHsc', '/O2', '/MD', '/DNOMINMAX', '/showIncludes',
        *[v for v in template if v.startswith('/I')], '/I'+str(original.parent),
        *['/I'+str(ROOT/n) for n in ('engine/cpu/include', 'engine/core/include', 'engine/chips/include')]]
    objects = {}
    for name, path in (('reference', original), ('candidate', changed), ('bench', bench), ('trace', trace_cpp)):
        obj = out/(name+'.obj')
        log = run('compile-'+name, [cc, *flags, '/c', path, '/Fo'+str(obj)])
        found = [Path(m.group(1).strip()).resolve() for line in log.splitlines()
            if (m := re.match(r'Note: including file:\s+(.*)', line))]
        assert len(found) > 30
        for dependency in found:
            key, digest = str(dependency), sha(dependency)
            if key in base['inputs']:
                assert digest == base['inputs'][key], dependency
            protected[key] = digest
        objects[name] = obj
        artifacts[str(obj)] = sha(obj)
    link_inputs = template[template.index(str(bench))+3:]
    assert len([v for v in link_inputs if v.endswith('.obj')]) == 80
    executables = {}
    for label in ('reference', 'candidate'):
        for traced in (False, True):
            name = label+('-trace' if traced else '')
            exe = out/(name+'.exe')
            run('link-'+name, [cc, '/nologo', '/Fe'+str(exe), objects['bench'], objects[label],
                *([objects['trace']] if traced else []), *link_inputs])
            executables[name] = exe
            artifacts[str(exe)] = sha(exe)
    save(out/'epoch.json', dict(inputs=inputs, protected=protected, artifacts=artifacts, compilerJobs=1,
        productionChanged=False, providerRebuilt=False, clockChecksRemoved=False, grantsChanged=False))
    measured = next(c['command'] for c in base['commands'] if c['name'] == 'msvc-service-state')
    broken = next(c['command'][3] for c in base['commands'] if c['name'] == 'msvc-service-counter-negative')
    states, streams = [], []
    for label in ('reference', 'candidate'):
        for backend in ('exclusive', 'service'):
            cmd = [executables[label], *measured[1:10], backend]
            bad = list(cmd)
            bad[3] = broken
            assert 'before==warmup/(1000000000/hz)-1' in run(label+'-'+backend+'-negative', bad, 1)
            state = out/(label+'-'+backend+'-state.json')
            traced_cmd = [executables[label+'-trace'], *measured[1:10], backend, state]
            text = run(label+'-'+backend+'-trace', traced_cmd)
            trace_rows = parse_trace(text)
            fixture_oracle(trace_rows)
            streams.append(trace_rows)
            states.append(json.loads(state.read_text()))
    for stream in streams:
        compare(streams[0], stream)
    assert all(state == states[0] for state in states)
    negative = controls(streams[0])
    power = subprocess.check_output(['powercfg', '/getactivescheme'])
    save(out/'power-before.json', dict(scheme=power.decode(errors='replace')))
    for pair in range(14):
        for backend in (('exclusive', 'service') if pair % 2 == 0 else ('service', 'exclusive')):
            for label in (('reference', 'candidate') if pair % 2 == 0 else ('candidate', 'reference')):
                text = run(f'{pair}-{backend}-{label}', [executables[label], *measured[1:10], backend])
                record = json.loads(next(s.split('=', 1)[1] for s in text.splitlines() if s.startswith('checkedIrqBench=')))
                assert record['passed'] and record['interrupts'] == 10000 and record['affinityRestored']
                assert record['shutdownCompleted'] and not record['profileEnabled'] and not record['stateSnapshot']
                assert record['measuredVirtualNs'] == record['warmupNs'] == 100000000
                assert record['clockHz'] == 16000000 and record['irqHz'] == 100000 and record['requestedFactor'] == 0
                rows.append(dict(pair=pair, variant=label, backendName=backend, **record))
                save(out/'runs.json', rows)
    after = subprocess.check_output(['powercfg', '/getactivescheme'])
    save(out/'power-after.json', dict(scheme=after.decode(errors='replace')))
    assert power == after
    for name, digest in {**inputs, **protected, **artifacts}.items():
        assert sha(name) == digest, name
    stats = {}
    for backend in ('exclusive', 'service'):
        subset = [r for r in rows if r['backendName'] == backend]
        ratios = [next(r['achievedFactor'] for r in subset if r['pair'] == i and r['variant'] == 'candidate') /
            next(r['achievedFactor'] for r in subset if r['pair'] == i and r['variant'] == 'reference') for i in range(14)]
        stats[backend] = dict(medians={v: statistics.median(r['achievedFactor'] for r in subset if r['variant'] == v)
            for v in ('reference', 'candidate')}, pairedRatios=ratios, medianPairedRatio=statistics.median(ratios),
            candidateFasterPairs=sum(r > 1 for r in ratios), blocks={str(b): {v: statistics.median(r['achievedFactor']
                for r in subset if r['pair']//7 == b and r['variant'] == v) for v in ('reference', 'candidate')} for b in (0, 1)})
    save(out/'report.json', dict(passed=True, inputs=inputs, protected=protected, artifacts=artifacts, commands=commands,
        rows=rows, statistics=stats, completeCoreMmioEqual=True, ramEqual=True, comparatorNegativeControls=negative,
        badFirmwareRejected=4, compiler='msvc', nativeProviderRebuilt=False, compilerJobs=1, testsSequential=True,
        compilationDuringMeasurements=False, productionChanged=False, historicalRegressionResolved=False, fullAuditComplete=False))
    public = a.evidence_output.resolve()
    public.mkdir(parents=True, exist_ok=False)
    payload = {f.name: f.read_bytes() for f in out.iterdir() if f.suffix in ('.json', '.log', '.cpp')}
    payload.update({'source/'+f.name: f.read_bytes() for f in snapshots.iterdir()})
    archive = public/'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, raw in sorted(payload.items()):
            raw.decode('utf-8')
            assert b'\0' not in raw
            z.writestr(name, raw)
    import hashlib
    save(public/'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive), entries=len(payload),
        entrySha256={n: hashlib.sha256(raw).hexdigest() for n, raw in payload.items()}, statistics=stats,
        productionChanged=False, privatePcLogsIncluded=False, thirdPartyBodiesIncluded=False, binariesIncluded=False,
        fullAuditComplete=False))
    print(json.dumps(dict(passed=True, statistics=stats)), flush=True)


if __name__ == '__main__':
    main()
