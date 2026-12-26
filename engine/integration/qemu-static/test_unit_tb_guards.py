"""Exercise real native hint guards, and reject three deliberately broken DLLs.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import shlex
import subprocess
from native_packet_sdk import environment, sha, save
from prepare_provider_resources import dependencies
from profile_native_irq import replace
from test_context_retirement import verify

HELPERS = '''
#include <windows.h>
static __thread bool unit_guard_seen[3];
static int unit_guard_execute(CPUState *cpu) { return tcg_cpu_exec(cpu); }
static void unit_guard_check(bool condition, const char *name) {
    if (!condition) { fprintf(stderr,"unitTbGuardFailure=%s\\n",name); ExitProcess(97); }
}
static void unit_guard_mark(unsigned index, const char *name) {
    if (!unit_guard_seen[index]) { unit_guard_seen[index]=true;fprintf(stderr,"unitTbGuard=%s\\n",name); }
}
'''
PREPARE = '''
    const char *test=getenv("LQEMU_PRIVATE_TB_GUARD");
    bool override=test && !strcmp(test,"override");
    bool wrapper=test && !strcmp(test,"wrapper");
    bool unused=test && !strcmp(test,"unused");
    bool injected=false;
    uint32_t pending=cpu->cflags_next_tb;
    if (override && limit==1 && cpu->icount_budget>0 && pending==(uint32_t)-1) {
        pending=(curr_cflags(cpu)&~CF_COUNT_MASK)|CF_NO_GOTO_TB|2;
        cpu->cflags_next_tb=pending;injected=true;
    }
    if (wrapper)execute=unit_guard_execute;
'''
BEFORE = '''
    if (injected) {
        unit_guard_check(hint==UINT32_MAX && cpu->cflags_next_tb==pending,"override");
        unit_guard_mark(0,"override");
    }
    if (wrapper && limit==1 && cpu->icount_budget>0 && pending==(uint32_t)-1) {
        unit_guard_check(hint==UINT32_MAX && cpu->cflags_next_tb==pending,"wrapper");
        unit_guard_mark(1,"wrapper");
    }
'''
AFTER = '''
    if (unused && unconsumed) {
        unit_guard_check(cpu->cflags_next_tb==(uint32_t)-1,"unused");
        unit_guard_mark(2,"unused");
    }
'''


def instrument(text, variant):
    if variant == 'override':
        text = replace(text, 'cpu->cflags_next_tb == -1) {', 'true) {')
    elif variant == 'wrapper':
        text = replace(text, 'execute == tcg_cpu_exec && ', '')
    elif variant == 'unused':
        text = replace(text, '    if (hint != UINT32_MAX && cpu->cflags_next_tb == hint)\n        cpu->cflags_next_tb = -1;', '')
    else:
        assert variant == 'good'
    text = replace(text, '\nint lq_tcg_arm_run_slice(', HELPERS + '\nint lq_tcg_arm_run_slice(')
    text = replace(text, '    uint32_t hint = UINT32_MAX;', '    uint32_t hint = UINT32_MAX;' + PREPARE)
    text = replace(text, '    int status = lq_tcg_arm_run_resolved(runner, limit, execute, &result);',
        BEFORE + '    int status = lq_tcg_arm_run_resolved(runner, limit, execute, &result);\n'
        '    const bool unconsumed=hint!=UINT32_MAX && cpu->cflags_next_tb==hint;')
    return replace(text, '    // Always close, including an execution preflight refusal or native service.',
        AFTER + '    // Always close, including an execution preflight refusal or native service.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native', 'functional', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    native, functional = (json.loads(file.read_text()) for file in (args.native, args.functional))
    assert native['passed'] and not native['nativeObjectReuse'] and functional['passed']
    assert functional['publicAbiProcesses'] == 8 and functional['unusedUnitExitExercised']
    verify(native)
    for group in ('inputs', 'artifacts'):
        for file, digest in functional[group].items():
            assert sha(file) == digest, file
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs = {str(file.resolve()): sha(file) for file in (args.native, args.functional, Path(__file__),
        Path(__file__).with_name('native_packet_sdk.py'), Path(__file__).with_name('prepare_provider_resources.py'),
        Path(__file__).with_name('profile_native_irq.py'), Path(__file__).with_name('test_context_retirement.py'))}
    env = environment(Path(native['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_')):
            env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    commands, generated, artifacts, providers = [], {}, {}, {}

    def run(name, command, cwd, run_env=env, expected=0):
        command = list(map(str, command))
        log = out / (name + '.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=cwd, env=run_env, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=command, cwd=str(cwd), returncode=result.returncode,
            expected=expected, log=str(log), logSha256=sha(log)))
        save(out / 'commands.json', commands)
        body = log.read_text(encoding='utf-8', errors='replace')
        assert result.returncode == expected, (name, result.returncode, body[-2000:])
        artifacts[str(log)] = sha(log)
        return body

    row = next(row for row in native['commands'] if '-c' in row['command'] and Path(row['command'][row['command'].index('-c') + 1]).name == 'arm_slice.c')
    original = Path(row['command'][row['command'].index('-c') + 1])
    if not original.is_absolute():
        original = (Path(row['cwd']) / original).resolve()
    assert sha(original) == native['sourceHashes'][str(original)]
    trusted = {Path(file).resolve(): digest for group in ('sourceHashes', 'externalHashes') for file, digest in native[group].items()}
    for variant in ('good', 'override', 'wrapper', 'unused'):
        directory = out / variant
        directory.mkdir()
        source = directory / 'arm_slice.c'
        source.write_bytes(instrument(original.read_text(), variant).encode())
        generated[str(source)] = sha(source)
        scan = list(row['dependencies'])
        scan[next(i for i, value in enumerate(scan) if Path(value).name == original.name)] = str(source)
        scan[1:1] = ['-I' + str(original.parent)]
        closure = dependencies(run(variant + '-deps', scan, row['cwd']).encode(), Path(row['cwd']))
        allowed = {**trusted, source: sha(source)}
        for file in closure:
            assert file in allowed and sha(file) == allowed[file], file
        receipt = directory / 'closure.json'
        save(receipt, {str(file): sha(file) for file in closure})
        generated[str(receipt)] = sha(receipt)
        command = list(row['command'])
        command[command.index('-c') + 1] = str(source)
        command[1:1] = ['-I' + str(original.parent)]
        obj = directory / 'slice.obj'
        for flag, value in (('-o', obj), ('-MF', directory / 'slice.d'), ('-MQ', obj)):
            command[command.index(flag) + 1] = str(value)
        run(variant + '-compile', command, row['cwd'])
        artifacts[str(obj)] = sha(obj)
        link = list(native['linkCommand'])
        index = next(i for i, value in enumerate(link) if value.startswith('@'))
        objects = shlex.split(Path(link[index][1:]).read_text())
        assert objects.count(row['output']) == 1
        response = directory / 'objects.rsp'
        response.write_bytes(('\n'.join(shlex.quote(str(obj) if value == row['output'] else value) for value in objects) + '\n').encode())
        generated[str(response)] = sha(response)
        link[index] = '@' + str(response)
        dll = directory / 'provider.dll'
        link[link.index('-o') + 1] = str(dll)
        link = ['-Wl,-Map,' + str(directory / 'provider.map') if value.startswith('-Wl,-Map,') else value for value in link]
        assert not any('out-implib' in value or 'output-def' in value for value in link)
        run(variant + '-link', link, native['commands'][0]['cwd'])
        artifacts[str(dll)] = sha(dll)
        providers[variant] = dll
    positives, negatives = [], []
    for compiler in ('gcc', 'msvc'):
        case = next(case for case in functional['abiCases'] if case['compiler'] == compiler and case['mode'] == 'unit' and case['variant'] == 'candidate')
        template = next(row['command'] for row in functional['commands'] if row['name'] == case['name'])
        for mode in ('override', 'wrapper', 'unused'):
            run_env = dict(env, LQEMU_PRIVATE_TB_GUARD=mode)
            for variant in ('good', mode):
                body = run(compiler + '-' + mode + '-' + variant, [template[0], providers[variant], template[2]], out,
                    run_env, expected=0 if variant == 'good' else 97)
                if variant == 'good':
                    assert 'unitTbGuard=' + mode in body and 'RCU callbacks drained and thread joined; pending=0' in body
                    assert 'unitTbGuardFailure=' not in body and 'quarantined' not in body
                    positives.append(dict(compiler=compiler, mode=mode))
                else:
                    assert 'unitTbGuardFailure=' + mode in body
                    negatives.append(dict(compiler=compiler, mode=mode))
    assert len(positives) == len(negatives) == 6
    for group in (inputs, generated, artifacts):
        for file, digest in group.items():
            assert sha(file) == digest, file
    verify(native)
    save(out / 'report.json', dict(passed=True, inputs=inputs, generated=generated, artifacts=artifacts, commands=commands,
        positiveCases=positives, negativeCases=negatives, positiveProcesses=6, negativeProcesses=6, compilerJobs=1,
        privateUnitsPerProvider=1, privateProviders=4, throughputMeasured=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, positiveProcesses=6, negativeProcesses=6)))


if __name__ == '__main__':
    main()
