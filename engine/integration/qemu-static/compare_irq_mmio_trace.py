"""Compare complete accepted MMIO streams in a private instrumented Core client.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile
from test_service_api import ROOT, sha, save, vc_environment


def parse_trace(text):
    rows = []
    for line in text.splitlines():
        if not line.startswith('irqMmio='):
            continue
        fields = line.split('=', 1)[1].split(',')
        assert len(fields) == 5 and fields[0] in ('R', 'W'), line
        row = (fields[0], *map(int, fields[1:]))
        assert row[2] <= 0xffffffff and row[3] in (1, 2, 4) and 0 <= row[4] <= 0xffffffff
        assert row[1] >= 0 and (not rows or row[1] >= rows[-1][1]), line
        rows.append(row)
    assert rows
    return rows


def compare(left, right):
    assert len(left) == len(right), ('event count', len(left), len(right))
    for index, (a, b) in enumerate(zip(left, right)):
        assert a == b, ('event mismatch', index, a, b)


def fixture_oracle(rows):
    # checked_irq.S: seven Core MMIO setup stores, followed by one TIM2_SR
    # clear per accepted handler. NVIC is handled inside the CPU provider;
    # RAM accesses are outside this trace. This fixture has no MMIO loads.
    setup = [(0x40023840, 1), (0x40000028, 0), (0x4000002c, 159),
        (0x40000014, 1), (0x40000010, 0), (0x4000000c, 1), (0x40000000, 1)]
    assert len(rows) == 7+19999
    assert [(r[2], r[4]) for r in rows[:7]] == setup
    assert all(r[0] == 'W' and r[3] == 4 for r in rows)
    handlers = rows[7:]
    assert all(r[2] == 0x40000010 and r[4] == 0 for r in handlers)
    assert all(b[1]-a[1] == 10000 for a, b in zip(handlers, handlers[1:]))
    assert 0 < handlers[0][1] < 20000 and handlers[-1][1] < 200000000


def controls(rows):
    probes = {}
    for name, column in (('timestamp', 1), ('address', 2), ('width', 3), ('value', 4)):
        changed = list(rows)
        entry = list(changed[len(rows)//2])
        entry[column] ^= 1
        changed[len(rows)//2] = tuple(entry)
        probes[name] = changed
    probes['missing'] = rows[:-1]
    probes['duplicate'] = rows + rows[-1:]
    index = next(i for i in range(len(rows)-1) if rows[i] != rows[i+1])
    swapped = list(rows)
    swapped[index], swapped[index+1] = swapped[index+1], swapped[index]
    probes['order'] = swapped
    for name, candidate in probes.items():
        try:
            compare(rows, candidate)
        except AssertionError:
            continue
        raise AssertionError(('negative control accepted', name))
    return list(probes)


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--baseline', type=Path, required=True, help='Accepted service-empty-pump benchmark directory')
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--evidence-output', type=Path, required=True)
    a = p.parse_args()
    out = a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    baseline = a.baseline.resolve()
    reference = baseline/'report.json'
    report = json.loads(reference.read_text(encoding='utf-8'))
    assert report['passed'] and report['comparison'] == 'service-empty-pump' and not report['smoke']
    protected = {str(reference): sha(reference)}
    # All linked artifacts and the firmware/provider/descriptor remain immutable.
    for group in ('protected', 'artifacts'):
        for path, digest in report[group].items():
            assert sha(path) == digest, path
            protected[path] = digest
    source = ROOT/'core/src/mcu/lqemu/McuComponentChecked.cpp'
    bench = ROOT/'engine/tests/core_checked_irq_bench.cpp'
    for path in (source, bench):
        assert sha(path) == report['inputs'][str(path)], path
    inputs = {str(f): sha(f) for f in (source, bench, Path(__file__).resolve(),
        Path(__file__).with_name('test_service_api.py'))}
    snapshot = out/'source'
    snapshot.mkdir()
    for path in (source, bench, Path(__file__).resolve(), Path(__file__).with_name('test_service_api.py')):
        shutil.copy2(path, snapshot/path.name)
    text = source.read_text(encoding='utf-8')
    replacements = {
        'return lqemu::CheckedCpuScheduler::Read{value,[this,at]{afterIo(at);}};':
            'std::fprintf(stderr,"irqMmio=R,%llu,%u,%u,%u\\n",static_cast<unsigned long long>(at),address,size,value);\n'
            '                return lqemu::CheckedCpuScheduler::Read{value,[this,at]{afterIo(at);}};',
        'if(size!=4)subword->writeCheckedWidth(address,value,size,at);else module->writeRegisterAt(address,value,at);m_owner.collectSpiWireLocked(*module);':
            'if(size!=4)subword->writeCheckedWidth(address,value,size,at);else module->writeRegisterAt(address,value,at);m_owner.collectSpiWireLocked(*module);\n'
            '                    std::fprintf(stderr,"irqMmio=W,%llu,%u,%u,%u\\n",static_cast<unsigned long long>(at),address,size,value);'
    }
    for before, after in replacements.items():
        assert text.count(before) == 1, before
        text = text.replace(before, after)
    instrumented = out/'McuComponentCheckedTrace.cpp'
    instrumented.write_bytes(('#include <cstdio>\n'+text).encode('utf-8'))
    inputs[str(instrumented)] = sha(instrumented)
    commands = []
    env = vc_environment()
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
            env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1')

    def run(name, command, current=None, expected=0):
        command = list(map(str, command))
        log = out/(name+'.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=ROOT, env=current or env, stdout=stream,
                stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=command, returncode=result.returncode,
            expected=expected, log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert result.returncode == expected, (name, log.read_text(errors='replace')[-2500:])
        return log.read_text(encoding='utf-8', errors='replace')

    command = next(c['command'] for c in report['commands'] if c['name'] == 'msvc-benchmark-build')
    exe = out/'trace.exe'
    build_command = []
    for arg in command:
        if arg == str(bench):
            build_command += ['/showIncludes', '/I'+str(source.parent),
                *['/I'+str(ROOT/f) for f in ('engine/cpu/include', 'engine/core/include', 'engine/chips/include')],
                str(instrumented), str(bench)]
        elif arg.startswith('/Fo'):
            build_command.append('/Fo'+str(out)+'/')
        elif arg.startswith('/Fe'):
            build_command.append('/Fe'+str(exe))
        else:
            build_command.append(arg)
    inputs[command[0]] = sha(command[0])
    save(out/'epoch.json', dict(inputs=inputs, protected=protected, compilerJobs=1,
        privateInstrumentation=True, productionChanged=False))
    build_log = run('build', build_command)
    dependencies = {}
    for line in build_log.splitlines():
        match = re.match(r'Note: including file:\s+(.*)', line)
        if match:
            path = Path(match[1].strip()).resolve()
            dependencies[str(path)] = sha(path)
    assert len(dependencies) > 100, 'Compiler dependency output missing'
    for name, digest in dependencies.items():
        if name in report['inputs']:
            assert digest == report['inputs'][name], name
    save(out/'dependencies.json', dependencies)
    protected.update(dependencies)
    template = next(c['command'] for c in report['commands'] if c['name'] == 'msvc-service-state')
    streams, summaries, states = {}, [], []
    for backend in ('exclusive', 'service'):
        for mode in ('0', '1', 'default'):
            name = backend+'-'+mode
            current = dict(env)
            if mode != 'default':
                current['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP'] = mode
            state = out/(name+'-state.json')
            text = run(name, [exe, *template[1:10], backend, state], current)
            row = json.loads(next(line.split('=', 1)[1] for line in text.splitlines() if line.startswith('checkedIrqBench=')))
            assert row['passed'] and row['interrupts'] == 10000 and row['measuredVirtualNs'] == 100000000
            assert row['warmupNs'] == 100000000 and row['clockHz'] == 16000000 and row['irqHz'] == 100000
            assert row['affinityRestored'] and row['shutdownCompleted'] and row['stateSnapshot']
            assert row['backend'] == 'checked-'+backend and not row['profileEnabled']
            rows = parse_trace(text)
            fixture_oracle(rows)
            trace = out/(name+'-trace.json')
            save(trace, rows)
            streams[name] = rows
            states.append(json.loads(state.read_text()))
            summaries.append(dict(name=name, events=len(rows), operations=dict(Counter(r[0] for r in rows)),
                traceSha256=sha(trace), firstNs=rows[0][1], lastNs=rows[-1][1], interrupts=row['interrupts']))
    canonical = streams['exclusive-0']
    for rows in streams.values():
        compare(canonical, rows)
    assert all(state == states[0] for state in states)
    negative = controls(canonical)
    for path, digest in {**protected, **inputs}.items():
        assert sha(path) == digest, path
    result = dict(passed=True, inputs=inputs, protected=protected, commands=commands, rows=summaries,
        negativeControls=negative, completeAcceptedMmioStreamCompared=True, fullRamEqual=True,
        fixtureOraclePassed=True, mmioReadPathExercised=False, providerInternalMmioCompared=False,
        irqDeliveryTraceCompared=False, instrumentedTimesAreNotBenchmarks=True, nativeProviderRebuilt=False,
        coreObjectsReused=True, compilerJobs=1, testsSequential=True, historicalRegressionResolved=False,
        fullAuditComplete=False)
    save(out/'report.json', result)
    public = a.evidence_output.resolve()
    public.mkdir(parents=True, exist_ok=False)
    payload = {f.name: f.read_bytes() for f in out.iterdir() if f.suffix in ('.json', '.log', '.cpp')}
    payload.update({'source/'+f.name: f.read_bytes() for f in snapshot.iterdir()})
    archive = public/'evidencia-texto.zip'
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, raw in sorted(payload.items()):
            raw.decode('utf-8')
            assert b'\0' not in raw
            z.writestr(name, raw)
    import hashlib
    save(public/'manifesto.json', dict(passed=True, archive=archive.name, archiveSha256=sha(archive),
        entries=len(payload), entrySha256={n: hashlib.sha256(b).hexdigest() for n, b in payload.items()},
        rows=summaries, negativeControls=negative, binariesIncluded=False, thirdPartyBodiesIncluded=False,
        privatePcLogsIncluded=False, historicalRegressionResolved=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, events=len(canonical), processes=len(streams), negativeControls=len(negative))))


if __name__ == '__main__':
    main()
