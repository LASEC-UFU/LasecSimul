"""Compare exclusive/service IRQ paths in the same refreshed Core executable.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import time
import uuid
import zipfile
from test_service_api import ROOT, sha, save, vc_environment
from test_context_retirement import verify as verify_native


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--native-report', type=Path, required=True)
    p.add_argument('--pairs', type=int, default=14)
    p.add_argument('--duration-ms', type=int, default=100)
    p.add_argument('--compare-empty-pump', action='store_true', help='Compare disabled/enabled one-core service in the same executable')
    p.add_argument('--core-target', action='append', choices=('checked_xtensa_service_mcu_test', 'checked_sam3x_arduino_adc_corpus_test',
        'checked_cpu_service_scheduler_test', 'checked_cpu_service_idle_test', 'ghdl_arena_bridge_test',
        'ghdl_backend_real_ghdl_test', 'ghdl_lockstep_real_ghdl_test', 'fpga_component_real_ghdl_test'), default=[],
        help='Also rebuild this Core executable for subsequent functional regressions')
    a = p.parse_args()
    assert 2 <= a.pairs <= 30 and 100 <= a.duration_ms <= 1000
    out = a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs, protected, artifacts, commands, builds, executables = {}, {}, {}, [], {}, {}

    def load(path, digest=None):
        path = Path(path).resolve()
        h = sha(path)
        if digest:
            assert h == digest, path
        protected[str(path)] = h
        return json.loads(path.read_text(encoding='utf-8'))

    manifest = load(ROOT/'docs/auditoria/execucao/r07-avr-adc32u4-core/manifesto.json')
    ref = manifest['reports']['core']
    core = load(ref['path'], ref['sha256'])
    assert core['passed'] and core['completeMatrix']
    native = load(a.native_report)
    assert native['passed'] and native['diagnosticHooks'] is False
    verify_native(native)
    library = Path(native['provider'])
    protected[str(library)] = native['providerSha256']
    save(out/'native-reference.json', native)
    clock_dir = ROOT/'docs/auditoria/execucao/r04-clock-compare'
    clock = load(clock_dir/'manifesto.json')
    archive = clock_dir/clock['archive']
    assert sha(archive) == clock['archiveSha256']
    protected[str(archive)] = sha(archive)
    with zipfile.ZipFile(archive) as z:
        pairs = json.loads(z.read('reports/pairs.json'))
    sample = next(c['command'] for c in pairs['commands'] if len(c['command']) == 10 and c['command'][3].endswith('firmware-100000.elf'))
    descriptor, elf = Path(sample[2]), Path(sample[3])
    broken = elf.with_name('firmware-100000-broken.elf')
    index = {Path(f).resolve(): h for f, h in pairs['protected'].items()}
    for path in (descriptor, elf, broken):
        assert sha(path) == index[path.resolve()], path
        protected[str(path)] = sha(path)

    # Current own sources are bound before configuration, compilation or tests.
    names = subprocess.check_output(['git', 'ls-files', 'core/src', 'core/include', 'core/test', 'core/cmake', 'core/CMakeLists.txt',
        'engine/core', 'engine/cpu/include', 'engine/cpu/avr', 'engine/ip', 'engine/periph', 'engine/signal', 'engine/chips',
        'project/schema/block-library'], cwd=ROOT, text=True).splitlines()
    names += ['engine/tests/core_checked_irq_bench.cpp', 'engine/integration/qemu-static/benchmark_core_irq_backends.py',
        'engine/integration/qemu-static/test_service_api.py', 'engine/integration/qemu-static/test_context_retirement.py']
    for name in sorted(set(names)):
        path = ROOT/name
        inputs[str(path)] = sha(path)
        target = out/'source'/name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
    delta = []
    for name, digest in core['inputs'].items():
        path = Path(name)
        if sha(path) != digest:
            before = Path(ref['path']).parent/'source'/path.relative_to(ROOT)
            assert sha(before) == digest, before
            protected[str(before)] = digest
            delta.append(dict(path=name, before=digest, after=sha(path), snapshot=str(before)))
    save(out/'epoch.json', dict(inputs=inputs, protected=protected, sourceDelta=delta,
        nativeReport=str(a.native_report.resolve()), nativeSha256=sha(library), compilerJobs=2, testsSequential=True))

    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1', LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    settings = {k: v for k, v in env.items() if k.startswith('LASECSIMUL_LQEMU_')}

    def run(name, cmd, current=None, expected=0, timeout=180):
        current = current or env
        cmd = list(map(str, cmd))
        cmd[0] = shutil.which(cmd[0], path=current['PATH']) or cmd[0]
        started = datetime.now(timezone.utc).isoformat()
        begin = time.perf_counter()
        log = out/(name+'.log')
        with log.open('wb') as stream:
            result = subprocess.run(cmd, cwd=ROOT, env=current, stdout=stream, stderr=subprocess.STDOUT, timeout=timeout)
        commands.append(dict(name=name, command=cmd, returncode=result.returncode, expected=expected, startedUtc=started,
            elapsedSeconds=time.perf_counter()-begin, environment={k:v for k,v in current.items() if k.startswith('LASECSIMUL_LQEMU_')}, log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert result.returncode == expected, (name, log.read_text(errors='replace')[-6000:])
        return log.read_text(encoding='utf-8', errors='replace')

    includes = [ROOT/n for n in ('core/src', 'core/include', 'core/build/_deps/eigen-src', 'core/build/_deps/nlohmann_json-src/include')]
    for compiler in ('gcc', 'msvc'):
        state = core['builds'][compiler]
        original = Path(state['path'])
        for name, digest in state['objects'].items():
            assert sha(name) == digest, name
            protected[name] = digest
        directory = out/compiler
        directory.mkdir()
        build = directory/'build'
        shutil.copytree(original, build, copy_function=shutil.copy2)
        (build/'CMakeCache.txt').rename(build/('CMakeCache.reference-'+uuid.uuid4().hex+'.txt'))
        (build/'CMakeCache.txt').write_bytes(b'')
        current = vc_environment() if compiler == 'msvc' else dict(env)
        # Use exactly the same runtime controls in both toolchain environments.
        for key in list(current):
            if key.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
                current.pop(key)
        current.update(settings)
        current['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;C:/Program Files/CMake/bin;'+current['PATH']
        cc = Path(shutil.which('cl' if compiler == 'msvc' else 'gcc', path=current['PATH']))
        cxx = cc if compiler == 'msvc' else Path(shutil.which('g++', path=current['PATH']))
        for tool in (cc, cxx):
            inputs[str(tool)] = sha(tool)
        run(compiler+'-configure', ['cmake', '-S', ROOT/'core', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_COMPILER='+str(cc), '-DCMAKE_CXX_COMPILER='+str(cxx), '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
            '-DFETCHCONTENT_SOURCE_DIR_EIGEN='+str(includes[2]), '-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON='+str(includes[3].parent),
            '-DLASECSIMUL_CHECKED_CAMPAIGN_TARGETS='+';'.join(['checked_mcu_group_test', *a.core_target])], current, timeout=300)
        run(compiler+'-core-build', ['cmake', '--build', build, '--target', 'checked_mcu_campaign', '--parallel', '2'], current, timeout=1800)
        extra = {str(build/(target+'.exe')):sha(build/(target+'.exe')) for target in a.core_target}
        artifacts.update(extra)
        objects = sorted((build/'CMakeFiles/lasecsimul_test_common.dir').rglob('*.obj'))
        assert len(objects) == 80
        ninja = build/'build.ninja'
        artifacts[str(ninja)] = sha(ninja)
        section = ninja.read_text(encoding='utf-8').split('build checked_mcu_group_test.exe:')[1].split('\nbuild ')[0]
        found = re.findall(r'CMakeFiles[\\/]lasecsimul_test_common\.dir[\\/][^ ]+\.obj', section.splitlines()[0])
        assert {str(f.relative_to(build)).replace('\\', '/') for f in objects} == {f.replace('\\', '/') for f in found}
        libs = section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
        host = build/('lqemu_checked_host.lib' if compiler == 'msvc' else 'liblqemu_checked_host.a')
        for path in [*objects, host, build/'compile_commands.json']:
            artifacts[str(path)] = sha(path)
        exe = directory/'benchmark.exe'
        executables[compiler] = exe
        source = ROOT/'engine/tests/core_checked_irq_bench.cpp'
        if compiler == 'msvc':
            cmd = [cxx, '/nologo', '/std:c++20', '/EHsc', '/O2', '/MD', '/DNOMINMAX', *['/I'+str(f) for f in includes], source,
                '/Fo'+str(directory)+'/', '/Fe'+str(exe), *objects, host, *[v for v in libs if v != host.name]]
        else:
            cmd = [cxx, '-std=c++20', '-O3', '-municode', '-DNOMINMAX', *['-I'+str(f) for f in includes], source, '-o', exe,
                *objects, host, *[v for v in libs if v != host.name]]
        run(compiler+'-benchmark-build', cmd, current)
        artifacts[str(exe)] = sha(exe)
        unchanged = sum(sha(build/Path(f).relative_to(original)) == digest for f, digest in state['objects'].items())
        builds[compiler] = dict(path=str(build), referenceBuild=str(original), referenceObjectCount=len(state['objects']),
            referenceObjectsByteIdentical=unchanged, coreBuildFresh=False, nativeProviderRebuilt=False, extraTargets=extra)
        save(out/'builds.json', builds)

    def case(compiler, backend, name, firmware=elf, expected=0, snapshot=False, legacy=False, empty_pump=None, profile=False):
        cmd = [executables[compiler], library, descriptor, firmware, a.duration_ms, 100, 100000, 0, int(profile), 4]
        if not legacy:
            cmd.append(backend)
        state = out/(name+'-state.json')
        if snapshot:
            cmd.append(state)
        current = dict(env)
        if empty_pump == 'default':
            current.pop('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP', None)
        elif empty_pump is not None:
            current['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP'] = empty_pump
        body = run(name, cmd, current=current, expected=expected)
        if expected:
            assert 'before==warmup/(1000000000/hz)-1' in body, name
            return None
        row = json.loads(next(line.split('=', 1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
        assert row['passed'] and row['backend'] == 'checked-'+backend and row['shutdownCompleted']
        assert row['interrupts'] == 100*a.duration_ms and row['affinityRestored'] and row['profileEnabled'] == profile
        assert row['measuredVirtualNs'] == a.duration_ms*1000000 and row['warmupNs'] == 100000000
        assert row['clockHz'] == 16000000 and row['irqHz'] == 100000 and row['requestedFactor'] == 0 and row['ownerCpu'] == 4
        assert row['stateSnapshot'] == snapshot
        if snapshot:
            artifacts[str(state)] = sha(state)
            return json.loads(state.read_text())
        return dict(compiler=compiler, name=name, emptyPump=current.get('LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP'), **row)

    functional = []
    for compiler in ('gcc', 'msvc'):
        case(compiler, 'exclusive', compiler+'-legacy-interface', legacy=True)
        for backend in ('exclusive', 'service'):
            case(compiler, backend, compiler+'-'+backend+'-counter-negative', broken, expected=1)
        states = [case(compiler, backend, compiler+'-'+backend+'-state', snapshot=True) for backend in ('exclusive', 'service')]
        assert states[0] == states[1], (compiler, 'RAM/virtual-boundary mismatch')
        if a.compare_empty_pump:
            for mode in ('0', 'default'):
                state = case(compiler, 'service', compiler+'-service-state-'+mode, snapshot=True, empty_pump=mode)
                assert state == states[1], (compiler, mode, 'service RAM/virtual-boundary mismatch')
            case(compiler, 'service', compiler+'-service-disabled-counter-negative', broken, expected=1, empty_pump='0')
        assert states[0]['ramBytes'] >= 8 and len(states[0]['warmRamHex']) == 2*states[0]['ramBytes']
        functional.append(dict(compiler=compiler, fullRamAtWarmupAndEndEqual=True, ramBytes=states[0]['ramBytes'],
            exactIrqCounts=True, exactStopTimes=True, negativeControls=3 if a.compare_empty_pump else 2,
            serviceElisionRamCompared=a.compare_empty_pump, legacyInterfacePassed=True, fullMmioTraceCompared=False))
    power_before = subprocess.check_output(['powercfg', '/getactivescheme']).decode(errors='replace')
    save(out/'power-before.json', dict(scheme=power_before))
    rows = []
    for pair in range(a.pairs):
        for compiler in (('gcc', 'msvc') if pair % 2 == 0 else ('msvc', 'gcc')):
            selections = ('0', '1') if a.compare_empty_pump else ('exclusive', 'service')
            for selection in (selections if pair % 2 == 0 else selections[::-1]):
                backend = 'service' if a.compare_empty_pump else selection
                rows.append(dict(pair=pair, **case(compiler, backend, 'pair-'+str(pair)+'-'+compiler+'-'+selection,
                    empty_pump=selection if a.compare_empty_pump else None)))
                save(out/'runs.json', rows)
    diagnostics = []
    if a.compare_empty_pump:
        for compiler in ('gcc', 'msvc'):
            for mode in ('0', '1'):
                diagnostics.append(case(compiler, 'service', 'profile-'+compiler+'-'+mode, empty_pump=mode, profile=True))
            counts = diagnostics[-2:]
            assert counts[1]['events'] < counts[0]['events'] and counts[1]['steps'] < counts[0]['steps']
    power_after = subprocess.check_output(['powercfg', '/getactivescheme']).decode(errors='replace')
    save(out/'power-after.json', dict(scheme=power_after))
    assert power_before == power_after
    verify_native(native)
    for group in (inputs, protected, artifacts):
        for path, digest in group.items():
            assert sha(path) == digest, path
    column = 'emptyPump' if a.compare_empty_pump else 'backend'
    left, right = ('0', '1') if a.compare_empty_pump else ('checked-exclusive', 'checked-service')
    medians = {c: {b.removeprefix('checked-'): statistics.median(r['achievedFactor'] for r in rows if r['compiler'] == c and r[column] == b)
        for b in (left, right)} for c in ('gcc', 'msvc')}
    ratios = {c: [next(r['achievedFactor'] for r in rows if r['pair'] == pair and r['compiler'] == c and r[column] == right) /
        next(r['achievedFactor'] for r in rows if r['pair'] == pair and r['compiler'] == c and r[column] == left)
        for pair in range(a.pairs)] for c in ('gcc', 'msvc')}
    save(out/'report.json', dict(passed=True, smoke=a.pairs < 14, inputs=inputs, protected=protected, artifacts=artifacts, commands=commands,
        builds=builds, sourceDelta=delta, rows=rows, diagnostics=diagnostics, functional=functional, medians=medians,
        comparison='service-empty-pump' if a.compare_empty_pump else 'backends', pairedRatios=ratios,
        serviceToExclusiveRatios=None if a.compare_empty_pump else ratios,
        nativeProviderSha256=sha(library), firmwareSha256=sha(elf), descriptorSha256=sha(descriptor), environment=settings,
        compilerJobs=2, testsSequential=True, interleaved=True, sameBinaryForBothBackends=True, compilationDuringMeasurements=False,
        profilingInMeasurements=False, grantsChanged=False, hostFrequencyControlled=False, powerSchemePreserved=True,
        fullMmioTraceCompared=False, performanceChangePromoted=False, historicalRegressionResolved=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, windows=len(rows), medians=medians)), flush=True)


if __name__ == '__main__':
    main()
