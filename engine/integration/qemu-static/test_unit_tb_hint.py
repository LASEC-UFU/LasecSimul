"""Replay full checkpoint state and exercise unit/batched public execution.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
from native_packet_sdk import environment, sha, save
from prepare_provider_resources import dependencies
from profile_native_irq import replace
from run_checkpoint_cost import differences
from test_context_retirement import verify
from test_service_api import ROOT, vc_environment


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('candidate', 'reference', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--parent-native', type=Path, help='Parent of a fresh full Native rebuild')
    args = parser.parse_args()
    candidate = json.loads(args.candidate.read_text())
    reference = json.loads(args.reference.read_text())
    parent_path = args.parent_native.resolve() if args.parent_native else Path(candidate['nativeReport'])
    parent = json.loads(parent_path.read_text())
    assert candidate['passed']
    private = bool(candidate['nativeObjectReuse'])
    if private:
        assert candidate['privateCandidate'] and sha(parent_path) == candidate['parentNativeReportSha256']
    else:
        assert args.parent_native and candidate['sourceUnits'] == 722
    assert reference['passed'] and reference['functionalProcesses'] == 232
    verify(candidate)
    verify(parent)
    for group in ('inputs', 'artifacts'):
        for file, digest in reference[group].items():
            assert sha(file) == digest, file
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    inputs = {str(file.resolve()): sha(file) for file in (args.candidate, args.reference, parent_path,
        Path(__file__), Path(__file__).with_name('run_checkpoint_cost.py'), Path(__file__).with_name('test_service_api.py'),
        Path(__file__).with_name('test_context_retirement.py'), Path(__file__).with_name('prepare_provider_resources.py'),
        Path(__file__).with_name('native_packet_sdk.py'), Path(__file__).with_name('profile_native_irq.py'))}
    env = environment(Path(parent['sdkRoot']))
    for key in list(env):
        if key.startswith(('LQEMU_', 'LASECSIMUL_')):
            env.pop(key)
    env['LASECSIMUL_LQEMU_CLOCK'] = 'rational'
    commands, artifacts, cases = [], {}, []

    def run(name, command, run_env=env):
        command = list(map(str, command))
        log = out / (name + '.log')
        with log.open('wb') as stream:
            result = subprocess.run(command, cwd=out, env=run_env, stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=command, cwd=str(out), returncode=result.returncode,
                             log=str(log), logSha256=sha(log)))
        save(out / 'commands.json', commands)
        text = log.read_text(encoding='utf-8', errors='replace')
        assert not result.returncode, (name, text[-2000:])
        artifacts[str(log)] = sha(log)
        return text

    selected = {case['name']: case['kind'] for case in reference['cases']}
    for row in reference['commands']:
        name = row['name']
        if name not in selected:
            continue
        kind = selected[name]
        command = list(row['command'])
        exe = Path(command[0])
        assert sha(exe) == reference['inputs'][str(exe)]
        inputs[str(exe)] = sha(exe)
        command[1] = candidate['provider']
        old_ram = old_state = ram = state = None
        if kind == 'checkpoint':
            old_ram = Path(command[-1])
            ram = out / (name + '.ram')
            command[-1] = str(ram)
        elif kind == 'loop':
            old_state, old_ram = map(Path, command[-2:])
            state, ram = out / (name + '.json'), out / (name + '.ram')
            command[-2:] = [str(state), str(ram)]
        run_env = dict(env)
        if '-ignored-' in name:
            hook = name.split('-ignored-', 1)[1].rsplit('-', 1)[0]
            run_env[hook] = 'invalid-private-command'
        actual = run(name, command, run_env)
        assert 'RCU callbacks drained and thread joined; pending=0' in actual and 'quarantined' not in actual
        expected = Path(row['log']).read_text(encoding='utf-8')
        if kind == 'checkpoint':
            parsed = False
            for prefix in ('coreCheckpointState=', 'prefixState='):
                values = lambda text: [json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
                left, right = values(expected), values(actual)
                assert left == right, (name, prefix)
                if left:
                    assert ram.read_bytes() == old_ram.read_bytes()
                    artifacts[str(ram)] = sha(ram)
                    parsed = True
            if not parsed:
                marker = 'Helper-memory barrier/rollback/RCU checks passed' if 'stack-' in name or 'vector-host' in name else 'Exception-transition prefix refused without host effects'
                assert marker in actual
        elif kind == 'loop':
            assert not differences(json.loads(old_state.read_text()), json.loads(state.read_text()), old_ram.read_bytes(), ram.read_bytes()), name
            for file in (state, ram):
                artifacts[str(file)] = sha(file)
        else:
            assert kind == 'save-load'
            values = lambda text: [json.loads(line) for line in text.splitlines() if line.startswith('{')]
            assert values(expected) == values(actual) and len(values(actual)) == 1
        cases.append(dict(name=name, kind=kind))
    assert len(cases) == 232
    # Reuse the public DLL client's independent architectural assertions.
    source = ROOT / 'engine/tests/cpu_checked_dll_client.c'
    inputs[str(source)] = sha(source)
    for file in (ROOT / 'engine/cpu/include').rglob('*.h'):
        inputs[str(file)] = sha(file)
    unit = replace(source.read_text(), 'api->run(cpu,budget-completed,&answer)',
        'api->run(cpu,(budget-completed)>1?1:(budget-completed),&answer)')
    unit = replace(unit, '        if(answer.result.stop==stop){CHECK(completed==count);return;}',
        '        if(answer.result.stop==LQ_STOP_BUDGET && (stop!=LQ_STOP_BUDGET || completed<count))continue;\n'
        '        if(answer.result.stop==stop){CHECK(completed==count);return;}')
    unit = replace(unit, '    LqCpuIdleState planned;if(idle_query(&planned))',
        '    CHECK(api->request_exit(cpu));run_to(0,LQ_STOP_EXIT,1);CHECK(cycles()==0);\n'
        '    LqCpuIdleState planned;if(idle_query(&planned))')
    generated = out / 'unit-client.c'
    generated.write_bytes(unit.encode())
    artifacts[str(generated)] = sha(generated)
    # Reuse the descriptor of the accepted public save/load client. The
    # receipt and its artifacts were verified before executing any cases.
    descriptor = next(Path(row['command'][2]) for row in reference['commands'] if selected.get(row['name']) == 'save-load')
    inputs[str(descriptor)] = sha(descriptor)
    msvc = vc_environment()
    abi_cases = []
    for compiler in ('gcc', 'msvc'):
        for mode, file in (('original', source), ('unit', generated)):
            directory = out / (compiler + '-' + mode)
            directory.mkdir()
            exe = directory / 'client.exe'
            if compiler == 'gcc':
                tool = Path(parent['sdkRoot']) / 'bin/gcc.exe'
                flags = ['-std=c11', '-O2', '-municode', '-I' + str(ROOT / 'engine/cpu/include')]
                scan = run('deps-' + compiler + '-' + mode, [tool, *flags, '-M', file])
                for dependency in dependencies(scan.encode(), out):
                    inputs[str(dependency)] = sha(dependency)
                command = [tool, *flags, file, '-o', exe]
                compile_env = env
            else:
                tool = Path(shutil.which('cl', path=msvc['PATH']))
                command = [tool, '/nologo', '/std:c11', '/O2', '/showIncludes', '/D_CRT_SECURE_NO_WARNINGS',
                    '/I' + str(ROOT / 'engine/cpu/include'), file, '/Fe' + str(exe), '/Fo' + str(directory) + '/']
                compile_env = msvc
            inputs[str(tool)] = sha(tool)
            build_log = run('compile-' + compiler + '-' + mode, command, compile_env)
            if compiler == 'msvc':
                for line in build_log.splitlines():
                    match = re.match(r'Note: including file:\s+(.*)', line)
                    if match:
                        dependency = Path(match[1].strip()).resolve()
                        inputs[str(dependency)] = sha(dependency)
            artifacts[str(exe)] = sha(exe)
            for variant, provider in (('reference', parent['provider']), ('candidate', candidate['provider'])):
                name = compiler + '-' + mode + '-' + variant
                body = run(name, [exe, provider, descriptor])
                assert 'Idle query client:' in body and 'RCU callbacks drained and thread joined; pending=0' in body and 'quarantined' not in body
                abi_cases.append(dict(name=name, compiler=compiler, mode=mode, variant=variant))
    assert len(abi_cases) == 8
    for group in (inputs, artifacts):
        for file, digest in group.items():
            assert sha(file) == digest, file
    verify(candidate)
    verify(parent)
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, cases=cases,
        abiCases=abi_cases, functionalProcesses=232, publicAbiProcesses=8, toolchains=['gcc', 'msvc'], fullStateEqual=True,
        compilerJobs=1, privateCandidate=private, nativeObjectReuse=private, providerPromoted=False,
        unusedUnitExitExercised=True, throughputMeasured=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, functionalProcesses=232, publicAbiProcesses=8)))


if __name__ == '__main__':
    main()
