"""Build a private ARM unit-grant TB hint without changing the product provider.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
from native_packet_sdk import environment, sha, save
from prepare_provider_resources import dependencies
from profile_native_irq import replace
from provider_resource_info import inspect
from test_context_retirement import verify
from test_service_api import ROOT


def candidate(text):
    text = replace(text, '#include "arm_slice.h"', '#include "arm_slice.h"\n'
        '#include "exec/cpu-common.h"\n#include "exec/translation-block.h"\n#include "accel/tcg/tcg-accel-ops.h"')
    text = replace(text, '    int status = lq_tcg_arm_run_resolved(runner, limit, execute, &result);', '''    /* A unit grant cannot execute a longer TB. Ask for the same count-one
     * translation that native icount would select after rejecting that TB.
     * Preserve every current debug/chaining flag and any pending override.
     * The native decrementer and interrupt/exception paths remain in charge. */
    uint32_t hint = UINT32_MAX;
    if (limit == 1 && execute == tcg_cpu_exec && cpu->icount_budget > 0 &&
        cpu->cflags_next_tb == -1) {
        hint = (curr_cflags(cpu) & ~CF_COUNT_MASK) | 1;
        cpu->cflags_next_tb = hint;
    }
    int status = lq_tcg_arm_run_resolved(runner, limit, execute, &result);
    /* Halt, a host exit or a refusal may leave our unused hint behind.
     * Never clear a different override produced by native execution. */
    if (hint != UINT32_MAX && cpu->cflags_next_tb == hint)
        cpu->cflags_next_tb = -1;''')
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--native', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    native = json.loads(args.native.read_text())
    assert native['passed']
    verify(native)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    own = ROOT / 'engine/cpu/tcg/arm_slice.c'
    inputs = {str(file.resolve()): sha(file) for file in (args.native, Path(__file__), own,
        Path(__file__).with_name('native_packet_sdk.py'), Path(__file__).with_name('prepare_provider_resources.py'),
        Path(__file__).with_name('profile_native_irq.py'), Path(__file__).with_name('provider_resource_info.py'),
        Path(__file__).with_name('test_context_retirement.py'))}
    row = next(row for row in native['commands'] if '-c' in row['command'] and
               Path(row['command'][row['command'].index('-c') + 1]).name == 'arm_slice.c')
    original = Path(row['command'][row['command'].index('-c') + 1])
    if not original.is_absolute():
        original = (Path(row['cwd']) / original).resolve()
    assert sha(original) == native['sourceHashes'][str(original)]
    assert own.read_bytes() == original.read_bytes()
    source = out / 'arm_slice.c'
    source.write_bytes(candidate(original.read_text()).encode())
    generated = {str(source): sha(source)}
    env = environment(Path(native['sdkRoot']))
    commands, artifacts = [], {}

    def run(name, command, cwd):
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
        return raw.decode('utf-8')

    scan = list(row['dependencies'])
    scan[next(i for i, value in enumerate(scan) if Path(value).name == original.name)] = str(source)
    scan[1:1] = ['-I' + str(original.parent)]
    closure = dependencies(run('dependencies', scan, row['cwd']).encode(), Path(row['cwd']))
    trusted = {Path(file).resolve(): digest for group in ('sourceHashes', 'externalHashes') for file, digest in native[group].items()}
    trusted[source] = sha(source)
    for file in closure:
        assert file in trusted and sha(file) == trusted[file], file
    closure_file = out / 'closure.json'
    save(closure_file, {str(file): sha(file) for file in closure})
    generated[str(closure_file)] = sha(closure_file)
    command = list(row['command'])
    command[command.index('-c') + 1] = str(source)
    command[1:1] = ['-I' + str(original.parent)]
    obj = out / 'slice.obj'
    for flag, value in (('-o', obj), ('-MF', out / 'slice.d'), ('-MQ', obj)):
        command[command.index(flag) + 1] = str(value)
    run('compile', command, row['cwd'])
    artifacts[str(obj)] = sha(obj)
    link = list(native['linkCommand'])
    index = next(i for i, value in enumerate(link) if value.startswith('@'))
    objects = shlex.split(Path(link[index][1:]).read_text())
    assert objects.count(row['output']) == 1
    response = out / 'objects.rsp'
    response.write_bytes(('\n'.join(shlex.quote(str(obj) if value == row['output'] else value) for value in objects) + '\n').encode())
    generated[str(response)] = sha(response)
    link[index] = '@' + str(response)
    dll = out / 'provider.dll'
    link[link.index('-o') + 1] = str(dll)
    link = ['-Wl,-Map,' + str(out / 'provider.map') if value.startswith('-Wl,-Map,') else value for value in link]
    assert not any('out-implib' in value or 'output-def' in value for value in link)
    run('link', link, native['commands'][0]['cwd'])
    artifacts[str(dll)] = sha(dll)
    artifacts[str(out / 'provider.map')] = sha(out / 'provider.map')
    metadata = {}
    tool = Path(native['sdkRoot']) / 'bin/objdump.exe'
    assert sha(tool) == native['externalHashes'][str(tool)]
    inputs[str(tool)] = sha(tool)
    for name, provider in (('reference', native['provider']), ('candidate', dll)):
        text = run(name + '-metadata', [tool, '-p', provider], out)
        section = text.split('[Ordinal/Name Pointer] Table', 1)[1].split('The Function Table', 1)[0]
        metadata[name] = dict(exports=re.findall(r'^\s*\[\s*(\d+)\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)\s*$', section, re.M),
            imports=sorted(set(re.findall(r'DLL Name:\s*(\S+)', text))), resource={key: value for key, value in inspect(provider).items() if key != 'path'})
        assert len(metadata[name]['exports']) == 205
    assert metadata['reference'] == metadata['candidate']
    verify(native)
    for group in (inputs, generated, artifacts):
        for file, digest in group.items():
            assert sha(file) == digest, file
    # A derived private receipt, never a claim of a fresh Native rebuild.
    derived = {group: dict(native[group]) for group in ('sourceHashes', 'dependencyHashes', 'externalHashes', 'objectHashes', 'linkInputHashes')}
    derived['sourceHashes'][str(source)] = sha(source)
    derived['dependencyHashes'].update({str(file): sha(file) for file in closure})
    derived['objectHashes'].pop(row['output'])
    derived['objectHashes'][str(obj)] = sha(obj)
    derived['linkInputHashes'][str(response)] = sha(response)
    save(out / 'report.json', dict(passed=True, **derived, inputs=inputs, generated=generated, artifacts=artifacts,
        commands=commands, metadata=metadata, provider=str(dll), providerSha256=sha(dll), sdkRoot=native['sdkRoot'],
        nativeReport=str(args.native.resolve()), parentNativeReportSha256=sha(args.native),
        sourceUnits=722, nativeObjectReuse=True, nativeUnitsRebuilt=1, nativeUnitsReused=721, compilerJobs=1,
        privateCandidate=True, productionProviderPromoted=False, fullAuditComplete=False))
    verify(json.loads((out / 'report.json').read_text()))
    print(json.dumps(dict(passed=True, provider=str(dll), nativeUnitsRebuilt=1, nativeUnitsReused=721)))


if __name__ == '__main__':
    main()
