"""Separate TCG entry, execution and exit costs using private diagnostic DLLs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shlex
import statistics
import subprocess
from native_packet_sdk import environment, sha, save
from prepare_provider_resources import dependencies
from profile_native_irq import HEADER, instrument, replace
from test_context_retirement import verify


def tcg_profile(text):
    text = replace(text, '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "native-phase.h"')
    # Only the existing wrapper changes; every operation and order is retained.
    for old, new in (
        ('    cpu_exec_start(cpu);',
         '    LqNativeScope empty=lq_native_begin(15);lq_native_end(empty);\n'
         '    LqNativeScope start=lq_native_begin(12);cpu_exec_start(cpu);lq_native_end(start);'),
        ('    ret = cpu_exec(cpu);',
         '    LqNativeScope body=lq_native_begin(13);ret=cpu_exec(cpu);lq_native_end(body);'),
        ('    cpu_exec_end(cpu);',
         '    LqNativeScope end=lq_native_begin(14);cpu_exec_end(cpu);lq_native_end(end);')):
        text = replace(text, old, new)
    return text


def main():
    if not __debug__:
        raise SystemExit('Run without Python -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'core-build', 'fixture', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    native = json.loads(args.native.read_text())
    core = json.loads(args.core_build.read_text())
    fixture = json.loads(args.fixture.read_text())
    assert native['passed'] and core['passed'] and fixture['passed'] and core['currentCoreObjectGraph']
    verify(native)
    for group in ('inputs', 'protected', 'artifacts'):
        for file, digest in core[group].items():
            assert sha(file) == digest, file
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs = {str(file.resolve()): sha(file) for file in (args.native, args.core_build, args.fixture,
        Path(__file__), Path(__file__).with_name('profile_native_irq.py'),
        Path(__file__).with_name('prepare_provider_resources.py'),
        Path(__file__).with_name('native_packet_sdk.py'), Path(__file__).with_name('test_context_retirement.py'))}
    env = environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_LQEMU_', 'LASECSIMUL_TEST_')):
            env.pop(key)
    env.update(LASECSIMUL_LQEMU_CLOCK='rational', LASECSIMUL_LQEMU_IDLE_HORIZON='1',
               LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP='1')
    commands, generated, artifacts, candidates, results = [], {}, {}, {}, []

    def write(file, text):
        file.write_bytes(text.encode('utf-8'))
        generated[str(file)] = sha(file)

    def run(name, command, cwd=out):
        command = list(map(str, command))
        log = out / (name + '.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=command, cwd=str(cwd), returncode=result.returncode,
                             log=log.name, logSha256=sha(log)))
        save(out / 'commands.json', commands)
        raw = log.read_bytes()
        assert not result.returncode, (name, raw[-3000:])
        artifacts[str(log)] = sha(log)
        return raw

    header = HEADER.replace('[12]', '[16]').replace('i<12', 'i<16').replace('"tcgExecute"};',
        '"tcgExecute","cpuExecStart","cpuExecBody","cpuExecEnd","emptyPair"};')
    for stride in (67, 61):
        folder = out / str(stride)
        folder.mkdir()
        write(folder / 'native-phase.h', '#define LQ_NATIVE_STRIDE ' + str(stride) + '\n' + header)
        service = next(Path(file) for file in native['sourceHashes'] if Path(file).name == 'arm_service_cpu.inc')
        assert sha(service) == native['sourceHashes'][str(service)]
        inputs[str(service)] = sha(service)
        write(folder / service.name, replace(service.read_text(),
            'lq_tcg_arm_service_unbind(cpu->service,cpu->index);g_free(cpu);',
            'lq_tcg_arm_service_unbind(cpu->service,cpu->index);lq_native_dump(sizeof(Call));g_free(cpu);'))
        replacements = {}
        for row in native['commands']:
            command = list(row['command'])
            if '-c' not in command:
                continue
            file = Path(command[command.index('-c') + 1])
            if file.name not in ('arm_engine.c', 'tcg-accel-ops.c'):
                continue
            if not file.is_absolute():
                file = (Path(row['cwd']) / file).resolve()
            assert sha(file) == native['sourceHashes'][str(file)], file
            inputs[str(file)] = sha(file)
            body = file.read_text(encoding='utf-8')
            if file.name == 'tcg-accel-ops.c':
                body = tcg_profile(body)
            else:
                body = instrument(file.name, body).replace('lq_native_slots[12]', 'lq_native_slots[16]')
                body = body.removeprefix('#include "native-phase.h"\n')
                body = replace(body, '#include "qemu/osdep.h"', '#include "qemu/osdep.h"\n#include "native-phase.h"')
            dest = folder / file.name
            write(dest, body)
            scan = list(row['dependencies'])
            index = next(i for i, value in enumerate(scan) if Path(value).name == file.name)
            scan[index] = str(dest)
            scan[1:1] = ['-I' + str(folder), '-I' + str(file.parent)]
            closure = dependencies(run(str(stride) + '-deps-' + file.stem, scan, row['cwd']), Path(row['cwd']))
            allowed = {Path(f).resolve(): d for group in ('sourceHashes', 'externalHashes') for f, d in native[group].items()}
            allowed.update({Path(f).resolve(): d for f, d in generated.items()})
            assert all(f in allowed and sha(f) == allowed[f] for f in closure)
            receipt = folder / (file.stem + '-closure.json')
            save(receipt, {str(f): sha(f) for f in closure})
            generated[str(receipt)] = sha(receipt)
            obj = folder / (file.name + '.obj')
            command[command.index('-c') + 1] = str(dest)
            command[1:1] = ['-I' + str(folder), '-I' + str(file.parent)]
            for flag, value in (('-o', obj), ('-MF', folder / (file.stem + '.d')), ('-MQ', obj)):
                command[command.index(flag) + 1] = str(value)
            run(str(stride) + '-compile-' + file.stem, command, row['cwd'])
            artifacts[str(obj)] = sha(obj)
            replacements[row['output']] = str(obj)
        assert len(replacements) == 2
        link = list(native['linkCommand'])
        index = next(i for i, value in enumerate(link) if value.startswith('@'))
        old = shlex.split(Path(link[index][1:]).read_text())
        assert all(old.count(file) == 1 for file in replacements)
        response = folder / 'objects.rsp'
        write(response, '\n'.join(shlex.quote(replacements.get(file, file)) for file in old) + '\n')
        link[index] = '@' + str(response)
        dll = folder / 'profile.dll'
        link[link.index('-o') + 1] = str(dll)
        link = ['-Wl,-Map,' + str(folder / 'provider.map') if value.startswith('-Wl,-Map,') else value for value in link]
        run(str(stride) + '-link', link, native['commands'][0]['cwd'])
        artifacts[str(dll)] = sha(dll)
        candidates[stride] = dll
    # Both diagnostic builds must finish before any measurement window starts.
    template = list(next(row['command'] for row in fixture['commands'] if row['name'] == '0-exclusive-reference'))
    for file in template[2:4]:
        assert sha(file) == fixture['protected'][file]
        inputs[file] = sha(file)
    template[0] = core['binaries']['benchmark']
    for stride, dll in candidates.items():
        for repeat in range(3):
            for backend in ('exclusive', 'service'):
                command = list(template[:10])
                command[1] = str(dll)
                body = run(str(stride) + '-profile-' + str(repeat) + '-' + backend, [*command, backend]).decode('utf-8')
                bench = json.loads(next(line.split('=', 1)[1] for line in body.splitlines() if line.startswith('checkedIrqBench=')))
                profiles = [json.loads(line.split('=', 1)[1]) for line in body.splitlines() if line.startswith('nativeIrqProfile=')]
                assert bench['passed'] and bench['interrupts'] == 10000 and bench['affinityRestored'] and bench['shutdownCompleted']
                assert len(profiles) == 1
                profile = profiles[0]
                assert profile['stride'] == stride and profile['frequency'] > 0
                phases = profile['phases']
                calls = phases['cpuExecBody']['calls']
                assert calls > 10000 and phases['cpuExecStart']['calls'] == phases['cpuExecEnd']['calls'] == calls
                assert phases['emptyPair']['calls'] == calls and phases['emptyPair']['samples'] > 100
                mean = lambda value: value['sampleTicks'] * 1e9 / profile['frequency'] / value['samples'] if value['samples'] else 0
                floor = mean(phases['emptyPair'])
                normalized = {key: dict(**value, meanSampleNs=mean(value), calibratedMeanNs=max(0, mean(value) - floor)) for key, value in phases.items()}
                results.append(dict(stride=stride, repeat=repeat, backend=backend, emptyPairNs=floor, phases=normalized))
    for group in ('inputs', 'protected', 'artifacts'):
        for file, digest in core[group].items():
            assert sha(file) == digest, file
    for group in (inputs, generated, artifacts):
        for file, digest in group.items():
            assert sha(file) == digest, file
    verify(native)
    summary = {backend: {key: statistics.median(row['phases'][key]['calibratedMeanNs'] for row in results if row['backend'] == backend)
        for key in ('cpuExecStart', 'cpuExecBody', 'cpuExecEnd', 'instanceRun')} for backend in ('exclusive', 'service')}
    save(out / 'report.json', dict(passed=True, inputs=inputs, generated=generated, artifacts=artifacts, commands=commands,
        results=results, summary=summary, nativeReportSha256=sha(args.native), functionalProcesses=12,
        privateNativeUnitsPerStride=2, strides=[67, 61], compilerJobs=1, latencyEstimatesOnly=True,
        sdkSourceBodiesPublished=False, throughputAcceptance=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, summary=summary)))


if __name__ == '__main__':
    main()
