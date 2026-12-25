# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare identical ARM boundary sources with/without LTO in private DLLs."""
import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import statistics
import subprocess
from prepare_provider_resources import dependencies
from test_context_retirement import verify
from test_service_api import ROOT, sha, save
from compare_irq_mmio_trace import parse_trace, compare, fixture_oracle, controls


def main():
    if not __debug__: raise SystemExit('Run without Python -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'registry', 'benchmark', 'output'): parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--reuse-build',type=Path,help='Reuse exactly matching, completed compile/link commands from a preserved run')
    args = parser.parse_args(); out = args.output.resolve(); out.mkdir(parents=True, exist_ok=False)
    native = json.loads(args.native.read_text()); registry = json.loads(args.registry.read_text())
    bench = json.loads(args.benchmark.read_text())
    assert native['passed'] and registry['passed'] and bench['passed']; verify(native); verify(registry)
    protected = {str(file.resolve()): sha(file) for file in (args.native, args.registry, args.benchmark)}
    for group in ('inputs', 'protected', 'artifacts'):
        for file, digest in bench[group].items(): assert sha(file) == digest, file; protected[file] = digest
    selected = {'arm_engine.c', 'arm_instance.c', 'arm_run.c', 'arm_slice.c', 'prepared_run.c', 'host_io.c', 'arm_runtime.c'}
    rows = {Path(row['command'][row['command'].index('-c') + 1]).name: row for row in registry['commands'] if '-c' in row['command']}
    rows.update({Path(row['command'][row['command'].index('-c') + 1]).name: row for row in native['commands'] if '-c' in row['command']})
    allowed = {Path(file).resolve(): digest for report in (registry, native) for group in ('sourceHashes', 'dependencyHashes', 'externalHashes') for file, digest in report[group].items()}
    inputs = {str(Path(__file__).resolve()): sha(__file__)}
    snapshots = out / 'source'; snapshots.mkdir()
    for name in selected:
        own = ROOT / 'engine/cpu/tcg' / name
        source = next(Path(file) for file in native['sourceHashes'] if Path(file).name == name)
        assert own.read_bytes() == source.read_bytes(), name
        inputs[str(own)] = sha(own); inputs[str(source)] = sha(source); shutil.copy2(own, snapshots / name)
    for name in ('prepare_provider_resources.py', 'test_context_retirement.py', 'test_service_api.py', 'compare_irq_mmio_trace.py'):
        file = Path(__file__).with_name(name); inputs[str(file)] = sha(file); shutil.copy2(file, snapshots / name)
    shutil.copy2(__file__, snapshots / Path(__file__).name)
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_TEST_', 'LASECSIMUL_LQEMU_')): env.pop(key)
    compiler = Path(native['linkCommand'][0]); inputs[str(compiler)] = sha(compiler)
    env['PATH'] = str(compiler.parent) + ';' + env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    commands, artifacts, generated, results = [], {}, {}, []
    reused = {}
    build_root = args.reuse_build.resolve() if args.reuse_build else out
    if args.reuse_build:
        previous_commands=build_root/'commands.json';protected[str(previous_commands)]=sha(previous_commands)
        previous=json.loads(previous_commands.read_text())
        reused={row['name']:row for row in previous if '-deps-' in row['name'] or '-compile-' in row['name'] or row['name'] in ('standard-link','lto-link')}
        assert len(reused)==30 and all(row['returncode']==0 for row in reused.values())
        for name in selected:
            snapshot=build_root/'source'/name;assert snapshot.read_bytes()==(snapshots/name).read_bytes();protected[str(snapshot)]=sha(snapshot)
        executed=build_root/'source'/Path(__file__).name;protected[str(executed)]=sha(executed)
    def run(name, command, cwd=ROOT, expected=0):
        command = list(map(str, command)); log = out / (name + '.log')
        if name in reused:
            old=reused[name];assert command==old['command'] and str(cwd)==old['cwd'] and expected==old['expected'],name
            old_log=build_root/old['log'];assert sha(old_log)==old['logSha256'];shutil.copy2(old_log,log)
            commands.append(dict(old,reused=True,originalLog=str(old_log)));save(out/'commands.json',commands)
            return log.read_text(encoding='utf-8',errors='replace')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=300)
        commands.append(dict(name=name, command=command, cwd=str(cwd), returncode=result.returncode, expected=expected, log=log.name, logSha256=sha(log)))
        save(out / 'commands.json', commands)
        text = log.read_text(encoding='utf-8', errors='replace')
        assert result.returncode == expected, (name, text[-3000:])
        return text
    original_link = list(native['linkCommand']); rsp_index = next(i for i, value in enumerate(original_link) if value.startswith('@'))
    response = Path(original_link[rsp_index][1:]); objects = shlex.split(response.read_text())
    assert all(objects.count(rows[name]['output']) == 1 for name in selected)
    dlls = {}
    for variant in ('standard', 'lto'):
        directory = build_root / variant
        if not args.reuse_build:directory.mkdir()
        replacements = {}
        for name in sorted(selected):
            row = rows[name]; source = next(Path(file) for file in native['sourceHashes'] if Path(file).name == name)
            scan = list(row['dependencies']); indexes = [i for i, value in enumerate(scan) if Path(value).name == name]; assert len(indexes) == 1
            scan[indexes[0]] = str(source); scan.insert(1, '-I' + str(source.parent))
            closure = dependencies(run(variant + '-deps-' + source.stem, scan, row['cwd']).encode(), Path(row['cwd']))
            assert closure and all(file in allowed and sha(file) == allowed[file] for file in closure), name
            closure_file = directory / (source.stem + '-closure.json');closure_values={str(file):sha(file) for file in closure}
            if args.reuse_build:assert json.loads(closure_file.read_text())==closure_values
            else:save(closure_file,closure_values)
            generated[str(closure_file)] = sha(closure_file)
            obj = directory / (source.stem + '.obj'); command = list(row['command'])
            command[command.index('-c') + 1] = str(source); command.insert(1, '-I' + str(source.parent))
            for flag, value in (('-o', obj), ('-MF', directory / (source.stem + '.d')), ('-MQ', obj)): command[command.index(flag) + 1] = str(value)
            if variant == 'lto': command.insert(1, '-flto=2')
            run(variant + '-compile-' + source.stem, command, row['cwd']); replacements[row['output']] = str(obj); artifacts[str(obj)] = sha(obj)
        rsp = directory / 'objects.rsp';response_text='\n'.join(shlex.quote(replacements.get(value,value)) for value in objects)+'\n'
        if args.reuse_build:assert rsp.read_text()==response_text
        else:rsp.write_text(response_text,encoding='utf-8',newline='\n')
        generated[str(rsp)] = sha(rsp)
        link = list(original_link); link[rsp_index] = '@' + str(rsp)
        dll = directory / 'provider.dll'; link[link.index('-o') + 1] = str(dll)
        link = [('-Wl,-Map,' + str(directory / 'provider.map')) if value.startswith('-Wl,-Map,') else value for value in link]
        if variant == 'lto': link.insert(1, '-flto=2')
        run(variant + '-link', link, native['commands'][0]['cwd']); dlls[variant] = dll; artifacts[str(dll)] = sha(dll)
    template = next(row['command'] for row in bench['commands'] if row['name'] == '0-exclusive-reference')
    traced = next(row['command'] for row in bench['commands'] if row['name'] == 'reference-exclusive-trace')
    bad = next(row['command'][3] for row in bench['commands'] if row['name'] == 'reference-exclusive-negative')
    states, streams = [], []
    for variant, dll in [('canonical', Path(native['provider'])), *dlls.items()]:
        for backend in ('exclusive', 'service'):
            state = out / (variant + '-' + backend + '-state.json')
            text = run(variant + '-' + backend + '-trace', [traced[0], dll, *template[2:10], backend, state])
            trace = parse_trace(text); fixture_oracle(trace); streams.append(trace); states.append(json.loads(state.read_text())); artifacts[str(state)] = sha(state)
            if variant != 'canonical':
                command = [template[0], dll, *template[2:10], backend]; command[3] = bad
                assert 'before==warmup/(1000000000/hz)-1' in run(variant + '-' + backend + '-negative', command, expected=1)
    for trace in streams: compare(streams[0], trace)
    assert all(state == states[0] for state in states)
    negatives = controls(streams[0])
    for pair in range(14):
        for backend in (('exclusive', 'service') if pair % 2 == 0 else ('service', 'exclusive')):
            for variant in (('standard', 'lto') if pair % 2 == 0 else ('lto', 'standard')):
                text = run(f'{pair}-{backend}-{variant}', [template[0], dlls[variant], *template[2:10], backend])
                record = json.loads(next(line.split('=', 1)[1] for line in text.splitlines() if line.startswith('checkedIrqBench=')))
                assert record['passed'] and record['interrupts'] == 10000 and record['affinityRestored'] and record['shutdownCompleted'] and not record['profileEnabled'] and not record['stateSnapshot']
                assert record['measuredVirtualNs'] == record['warmupNs'] == 100000000 and record['irqHz'] == 100000 and record['clockHz'] == 16000000 and record['requestedFactor'] == 0
                results.append(dict(pair=pair, variant=variant, backendName=backend, **record)); save(out / 'runs.json', results)
    stats = {}
    for backend in ('exclusive', 'service'):
        ratios = [next(row['achievedFactor'] for row in results if row['pair'] == i and row['backendName'] == backend and row['variant'] == 'lto') /
                  next(row['achievedFactor'] for row in results if row['pair'] == i and row['backendName'] == backend and row['variant'] == 'standard') for i in range(14)]
        stats[backend] = dict(medianPairedRatio=statistics.median(ratios), fasterPairs=sum(value > 1 for value in ratios), pairedRatios=ratios,
            blocks={str(block): {variant: statistics.median(row['achievedFactor'] for row in results if row['backendName'] == backend and row['variant'] == variant and row['pair'] // 7 == block) for variant in dlls} for block in (0, 1)})
    verify(native); verify(registry)
    for file, digest in {**inputs, **protected, **artifacts, **generated}.items(): assert sha(file) == digest, file
    save(out / 'report.json', dict(passed=True, inputs=inputs, protected=protected, artifacts=artifacts, generated=generated, commands=commands, rows=results, statistics=stats,
                                  rebuiltUnitsPerVariant=7, reusedUnits=native['sourceUnits'] - 7, sourceChanged=False, grantsChanged=False, nativeChecksRemoved=False,
                                  mmioStreamsEqual=True, ramEqual=True, comparatorNegativeControls=negatives, badFirmwareRejected=4,
                                  promoted=False,compilerJobs=2,reusedBuild=str(build_root) if args.reuse_build else None,
                                  recompiledInThisRun=0 if args.reuse_build else 14,compilationDuringMeasurements=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, statistics=stats)))


if __name__ == '__main__': main()
