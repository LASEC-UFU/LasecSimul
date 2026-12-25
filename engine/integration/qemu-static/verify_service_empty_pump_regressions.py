"""Check Xtensa, SAM3X and unaffected two-core services after one-core elision.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import zipfile
from test_service_api import ROOT, sha, save, vc_environment
from test_service_scheduler import INCLUDES


def main():
    if not __debug__:
        raise SystemExit('Verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('benchmark', 'ordering', 'fractional-descriptor', 'output'):
        p.add_argument('--'+name, type=Path, required=True)
    a = p.parse_args()
    out = a.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs, commands, rows, build_commands, repaired_cohorts = {}, [], [], [], {}
    fixture = ROOT/'core/test/core/mcu/CheckedCpuServiceSchedulerTest.cpp'
    historical_core = {}

    def load(path):
        path = Path(path).resolve()
        inputs[str(path)] = sha(path)
        return json.loads(path.read_text(encoding='utf-8'))

    built, ordering = load(a.benchmark), load(a.ordering)
    assert built['passed'] and not built['smoke'] and built['comparison'] == 'service-empty-pump'
    assert ordering['passed'] and not ordering['smoke'] and ordering['backends'] == 'both'
    for report in (built, ordering):
        for group in ('inputs', 'artifacts'):
            for name, digest in report.get(group, {}).items():
                if sha(name) != digest:
                    assert Path(name).resolve() == fixture, name
                    snapshot = a.benchmark.resolve().parent/'source'/fixture.relative_to(ROOT)
                    assert sha(snapshot) == digest, snapshot
                    inputs[str(snapshot)] = digest
                    historical_core[name] = dict(sha256=digest, snapshot=str(snapshot), currentSha256=sha(name))
                else:
                    inputs[name] = digest
    fractional = a.fractional_descriptor.resolve()
    assert sha(fractional) == ordering['inputs'][str(fractional)]
    example = next(c['command'] for c in built['commands'] if c['name'] == 'gcc-service-state')
    provider, descriptor = Path(example[1]), Path(example[2])
    xt_manifest = load(ROOT/'docs/auditoria/execucao/r06-xtensa-servico-core/manifesto.json')
    xt = load(xt_manifest['campaigns']['core'])
    native = load(xt_manifest['campaigns']['native'])
    assert xt['passed'] and native['passed'] and sha(native['provider']) == native['providerSha256']
    published_native = load(ROOT/'docs/auditoria/execucao/r06-xtensa-servico-core/native-report.json')
    assert published_native['providerSha256'] == native['providerSha256']
    for group in ('inputs', 'protected', 'dependencyHashes', 'generated'):
        assert sorted(published_native[group].values()) == sorted(native[group].values()), group
    for name, dependency in native['runtimeDependencies'].items():
        assert published_native['runtimeDependencies'][name]['sha256'] == dependency['sha256']
        assert sha(dependency['path']) == dependency['sha256']
        inputs[dependency['path']] = dependency['sha256']
    historical_sources = {}
    for group in ('inputs', 'protected', 'dependencyHashes', 'generated'):
        for name, digest in native[group].items():
            if sha(name) == digest:
                inputs[name] = digest
                continue
            # A frozen provider is tested as built, not relabelled as today's
            # native source. Recover changed OWN inputs from matching Git bytes.
            if name in historical_sources:
                continue
            assert group in ('inputs', 'dependencyHashes')
            relative = Path(name).relative_to(ROOT).as_posix()
            versions = subprocess.check_output(['git', 'log', '-100', '--format=%H', '--', relative], cwd=ROOT, text=True).splitlines()
            match = None
            for commit in versions:
                raw = subprocess.check_output(['git', 'show', commit+':'+relative], cwd=ROOT)
                if hashlib.sha256(raw).hexdigest() == digest:
                    match = (commit, raw)
                    break
            assert match, (name, 'missing historical source bytes')
            snapshot = out/'before-native'/relative
            snapshot.parent.mkdir(parents=True, exist_ok=True)
            snapshot.write_bytes(match[1])
            inputs[str(snapshot)] = digest
            historical_sources[name] = dict(sha256=digest, commit=match[0], snapshot=str(snapshot), currentSha256=sha(name))
    sam_dir = ROOT/'docs/auditoria/execucao/r08-sam3x-adc-corpus-editor'
    sam_manifest = load(sam_dir/'manifesto.json')
    archive = sam_dir/sam_manifest['archive']
    assert sha(archive) == sam_manifest['archiveSha256']
    inputs[str(archive)] = sha(archive)
    with zipfile.ZipFile(archive) as z:
        sam = json.loads(z.read('reports/report.json'))
    assert sam['passed']

    def frozen_inputs(report, cmd):
        index = {Path(f).resolve(): h for group in ('inputs', 'protected', 'artifacts') for f, h in report.get(group, {}).items()}
        if report.get('provider'):
            index[Path(report['provider']).resolve()] = report['providerSha256']
        for name in cmd[1:4]:
            path = Path(name).resolve()
            assert sha(path) == index[path], path
            inputs[str(path)] = index[path]

    xt_commands = [c['command'] for c in xt['commands'] if c['command'][0].endswith('checked_xtensa_service_mcu_test.exe')]
    assert len(xt_commands) == 24
    sam_commands = [next(c for c in sam['commands'] if c['name'] == name)['command'] for name in
        ('native-1-0-service-idle1', 'native-0-123456789-service-idle0')]
    for cmd in xt_commands:
        frozen_inputs(xt, cmd)
    for cmd in sam_commands:
        frozen_inputs(sam, cmd)
    own = Path(__file__).resolve()
    inputs[str(own)] = sha(own)
    inputs[str(fixture)] = sha(fixture)
    (out/'runner.py').write_bytes(own.read_bytes())
    (out/'CheckedCpuServiceSchedulerTest.cpp').write_bytes(fixture.read_bytes())
    env = dict(os.environ)
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
            env.pop(key)
    env['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;'+env['PATH']
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1')

    # Relink the repaired test alone. Accepted Core archives/executables stay
    # immutable; the new client uses the exact same Scheduler implementation.
    for compiler in ('gcc', 'msvc'):
        build = Path(built['builds'][compiler]['path'])
        current = vc_environment() if compiler == 'msvc' else dict(env)
        current['PATH'] = 'C:/SourceCode/tools/msys64/ucrt64/bin;'+current['PATH']
        cc = Path(shutil.which('cl' if compiler == 'msvc' else 'g++', path=current['PATH']))
        inputs[str(cc)] = sha(cc)
        ninja = build/'build.ninja'
        section = ninja.read_text(encoding='utf-8').split('build checked_cpu_service_scheduler_test.exe:')[1].split('\nbuild ')[0]
        libraries = section.split('  LINK_LIBRARIES = ')[1].splitlines()[0].split()
        libraries = [str(build/name) if (build/name).is_file() else name for name in libraries]
        for name in libraries:
            if Path(name).is_file():
                inputs[str(Path(name))] = sha(name)
        binary = out/(compiler+'-cohort.exe')
        if compiler == 'msvc':
            cmd = [cc, '/nologo', '/std:c++20', '/EHsc', '/O2', '/MD', '/DNOMINMAX', *['/I'+str(f) for f in INCLUDES],
                fixture, '/Fo'+str(out/(compiler+'-cohort.obj')), '/Fe'+str(binary), *libraries]
        else:
            cmd = [cc, '-std=c++20', '-O3', '-municode', '-DNOMINMAX', *['-I'+str(f) for f in INCLUDES], fixture, '-o', binary, *libraries]
        log = out/(compiler+'-cohort-build.log')
        with log.open('wb') as stream:
            result = subprocess.run(list(map(str, cmd)), cwd=ROOT, env=current, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        build_commands.append(dict(name=compiler+'-cohort-build', command=list(map(str, cmd)), returncode=result.returncode,
            log=log.name, logSha256=sha(log)))
        save(out/'build-commands.json', build_commands)
        assert result.returncode == 0, log.read_text(errors='replace')[-4000:]
        inputs[str(binary)] = sha(binary)
        repaired_cohorts[compiler] = binary

    def compare(name, cmd, marker, idle='1'):
        traces = []
        for selection in ('0', '1', 'default'):
            current = dict(env)
            current['LASECSIMUL_LQEMU_IDLE_HORIZON'] = idle
            if selection != 'default':
                current['LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP'] = selection
            label = name+'-'+selection
            log = out/(label+'.log')
            with log.open('wb') as stream:
                result = subprocess.run(list(map(str, cmd)), cwd=ROOT, env=current, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
            commands.append(dict(name=label, command=list(map(str, cmd)), returncode=result.returncode, emptyPump=selection,
                idleHorizon=idle, log=log.name, logSha256=sha(log)))
            save(out/'commands.json', commands)
            body = log.read_text(encoding='utf-8', errors='replace')
            assert result.returncode == 0 and marker in body and 'quarantined' not in body, (label, body[-4000:])
            traces.append([line for line in body.splitlines() if line.startswith(marker)])
        assert traces[0] and traces[0] == traces[1] == traces[2], name
        rows.append(dict(name=name, modesEqual=True, comparedLines=len(traces[0]), comparedOutputPrefix=marker,
            fixtureOraclesPassed=True, wholeMemoryCompared=False))
        save(out/'runs.json', rows)

    # All client compilation finishes before these native functional runs.
    for compiler in ('gcc', 'msvc'):
        build = Path(built['builds'][compiler]['path'])
        for target in ('checked_cpu_service_scheduler_test', 'checked_cpu_service_idle_test'):
            assert str(build/(target+'.exe')) in built['artifacts']
        for hz, desc in ((16000000, descriptor), (12000000, fractional)):
            for mode in ('normal', 'cancel', 'read-throw', 'commit-throw', 'frontier-cancel'):
                compare(compiler+'-cohort-'+str(hz)+'-'+mode,
                    [repaired_cohorts[compiler], provider, desc, '0', mode], 'SERVICE_SCHEDULER ')
            for mode in ('systick', 'peer-systick', 'external', 'peer-external', 'cancel', 'timer-cancel'):
                compare(compiler+'-idle-'+str(hz)+'-'+mode,
                    [build/'checked_cpu_service_idle_test.exe', provider, desc, '0', mode], 'SERVICE_IDLE ')
    # The full Xtensa matrix and two expensive SAM corpus scenarios use MSVC.
    build = Path(built['builds']['msvc']['path'])
    for index, original in enumerate(xt_commands):
        cmd = [str(build/'checked_xtensa_service_mcu_test.exe'), *original[1:]]
        compare('xtensa-'+str(index), cmd, 'XTENSA SERVICE CIRCUIT ')
    for index, original in enumerate(sam_commands):
        cmd = [str(build/'checked_sam3x_arduino_adc_corpus_test.exe'), str(provider), *original[2:]]
        compare('sam-'+str(index), cmd, 'ARDUINO ADC CORPUS ', idle='1' if index == 0 else '0')
    for name, digest in inputs.items():
        assert sha(name) == digest, name
    save(out/'report.json', dict(passed=True, inputs=inputs, commands=commands, buildCommands=build_commands, rows=rows, testsSequential=True,
        compilers=dict(cohorts=['gcc', 'msvc'], xtensa=['msvc'], sam3x=['msvc']), historicalNativeSources=historical_sources,
        historicalCoreInputs=historical_core, testFixtureRelinked=True, coreArchivesReused=True, nativeProvidersRebuilt=False,
        fullSamCorpusMatrix=False, fullIntermediateMmioTraceCompared=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, scenarios=len(rows), processes=len(commands))), flush=True)


if __name__ == '__main__':
    main()
