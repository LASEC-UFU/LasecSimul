"""Regenerate frozen ARM QAPI/trace inputs from bound generator sources.
SDK bodies remain private; this does not approve redistribution or clean CI.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, data):
    Path(path).write_bytes((json.dumps(data, indent=2)+'\n').encode())


def child(root, name):
    path = (root/name).resolve()
    if path == root or not path.is_relative_to(root):
        raise ValueError('generator path escapes root: '+str(name))
    return path


def substitute(raw, source, output, sdk):
    for root, token in ((source, '@@SOURCE@@'), (output, '@@OUTPUT@@'), (sdk, '@@SDK@@')):
        for prefix in (str(root).replace('\\', '\\\\'), str(root), root.as_posix()):
            raw = re.sub(re.escape(prefix.encode()), lambda _: token.encode(), raw, flags=re.I)
    return raw


def auxiliary(name):
    return name.startswith('fs/native/out-module/ui/input-keymap-') or name in (
        'fs/native/out-module/block/module_block.h', 'fs/native/out-module/block/block-gen.c',
        'fs/native/out-module/arm-softmmu-gdbstub-xml.c')


def auxiliary_commands(text, targets):
    result = []
    for line in text.splitlines():
        if not line.startswith(' COMMAND = '):
            continue
        parts = shlex.split(line.split(' = ', 1)[1])
        capture = '--capture' in parts
        if capture:
            output = parts[parts.index('--capture')+1]
            start = parts.index('--')+1
            args = parts[start+1:]
        else:
            args = parts[1:]
            output = args[-1] if any('decodetree.py' in v for v in args) else args[1] if len(args) > 1 else ''
        name = 'fs/native/out-module/'+output
        if name not in targets:
            continue
        script = args[0]
        kind = 'decoder' if 'decodetree.py' in script else 'keymap' if 'keymap-gen' in script else 'gdb-xml' if 'feature_to_c.py' in script else 'block'
        result.append(dict(kind=kind, arguments=args, output=output, capture=capture))
    assert len(result) == 20 and len({r['output'] for r in result}) == 20
    return result


def validate(packet, recipe):
    plan_file = child(packet, recipe['generation']['plan'])
    assert sha(plan_file) == recipe['generation']['planSha256'], 'generator plan fingerprint changed'
    plan = json.loads(plan_file.read_text(encoding='utf-8'))
    parent_file = child(packet, recipe['generation']['parentRecipe'])
    assert sha(parent_file) == recipe['generation']['parentRecipeSha256']
    parent = json.loads(parent_file.read_text(encoding='utf-8'))
    assert parent['version'] == 3 and len(parent['units']) == 722
    for key in ('units', 'archives', 'explicit', 'link', 'sdkFiles', 'archiveProfile', 'sdkToolObservations'):
        assert recipe[key] == parent[key], ('generator changed parent build', key)
    extended = recipe['version'] == 5
    targets = {n: row['templateSha256'] for n, row in parent['files'].items()
        if n.startswith(('fs/native/out-module/qapi/', 'fs/native/out-module/trace/')) or (extended and auxiliary(n))}
    assert len(targets) == (624 if extended else 604) and plan['targets'] == targets
    expected = {n: row for n, row in parent['files'].items() if n not in targets}
    expected.update(plan['addedInputs'])
    assert recipe['files'] == expected
    assert not set(targets).intersection(recipe['files']), 'generated snapshots must be absent'
    assert plan['relativePathStyle'] == 'posix' and len(plan['commands']) == (279 if extended else 259)
    assert plan['commands'][0]['kind'] == 'qapi'
    traces = []
    for row in plan['commands'][1:259]:
        assert row['kind'] == 'trace' and row['arguments'][0] == '../src-module/scripts/tracetool.py'
        traces.append('fs/native/out-module/'+row['arguments'][-1])
    assert len(set(traces)) == len(traces) == 258
    assert set(traces) == {n for n in targets if n.startswith('fs/native/out-module/trace/')}
    if extended:
        text = (packet/'fs/native/out-module/build.ninja').read_text(encoding='utf-8')
        assert plan['commands'][259:] == auxiliary_commands(text, targets)
    assert sha(child(packet, 'native_generator_driver.py')) == recipe['generation']['driverSha256']
    assert sha(child(packet, 'native_generators.py')) == recipe['generation']['moduleSha256']
    return plan


def runtime(python, expected=None):
    python = python.resolve()
    if expected:
        assert sha(python) == expected['executableSha256'], 'generator Python fingerprint changed'
    cmd = [str(python), '-I', '-S', '-B', '-c', 'import json,sys;print(json.dumps(dict(prefix=sys.base_prefix,version=list(sys.version_info[:3]))))']
    info = json.loads(subprocess.check_output(cmd, text=True))
    prefix = Path(info['prefix']).resolve()
    if expected:
        assert info['version'] == expected['version'], 'generator Python version changed'
        for name, digest in expected['files'].items():
            assert sha(child(prefix, name)) == digest, ('generator runtime changed', name)
    return prefix, info['version']


def generate(packet, recipe, source, sdk, output, python, observe=False):
    plan = validate(packet, recipe)
    prefix, version = runtime(python, None if observe else recipe['generation']['pythonRuntime'])
    cwd = source/'native/out-module'
    cwd.mkdir(parents=True, exist_ok=True)
    assert all(not child(source, n[3:]).exists() for n in plan['targets']), 'generated input already present'
    logdir = output/'generator-logs'
    logdir.mkdir(exist_ok=False)
    allowed = {str(child(source, n[3:])): sha(child(source, n[3:])) for n in recipe['files']}
    initial = dict(allowed)
    executed, generated, requirements = [], {}, {}
    for index, row in enumerate(plan['commands']):
        args = [value.replace('@@SOURCE@@', source.as_posix()) for value in row['arguments']]
        if row['kind'] == 'trace':
            child(cwd, args[-1]).parent.mkdir(parents=True, exist_ok=True)
        report = logdir/('%03d.json' % index)
        command = [str(python), '-I', '-S', '-B', str(packet/'native_generator_driver.py'), '--source', str(source),
            '--report', str(report), '--script', args[0]]
        if 'output' in row:
            dest = child(cwd, row['output'])
            dest.parent.mkdir(parents=True, exist_ok=True)
            command += ['--output-file', str(dest)]
            if row['capture']:
                command += ['--capture', str(dest)]
        command += ['--', *args[1:]]
        result = subprocess.run(command, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        (logdir/('%03d.stderr' % index)).write_bytes(result.stderr)
        data = json.loads(report.read_text()) if report.is_file() else {}
        executed.append(dict(index=index, kind=row['kind'], command=command, returncode=result.returncode,
            report=report.name, reportSha256=sha(report) if report.exists() else None,
            stderrSha256=hashlib.sha256(result.stderr).hexdigest(), stdoutSha256=hashlib.sha256(result.stdout).hexdigest()))
        save(output/'generator-commands.json', executed)
        assert result.returncode == 0 and data.get('passed'), ('generator failed', index, data.get('error'), data.get('denied'))
        assert data['relativePathStyle'] == 'posix' and data['isolated'] and data['siteDisabled']
        for name, digest in data['sourceReads'].items():
            assert name in allowed and allowed[name] == digest, ('unbound generator read', index, name)
        for name, digest in data['sourceWrites'].items():
            path = Path(name)
            assert path.is_relative_to(cwd/'qapi') or path.is_relative_to(cwd/'trace') or ('output' in row and path == child(cwd, row['output']))
            allowed[name] = digest
            generated[name] = digest
        for name, digest in data['runtimeFiles'].items():
            assert name not in requirements or requirements[name] == digest
            requirements[name] = digest
            if not observe:
                assert recipe['generation']['pythonRuntime']['files'].get(name) == digest, ('unbound Python runtime input', name)
    for name, digest in initial.items():
        assert sha(name) == digest, ('generator modified input', name)
    for name, expected in plan['targets'].items():
        path = child(source, name[3:])
        assert str(path) in generated and sha(path) == generated[str(path)]
        assert hashlib.sha256(substitute(path.read_bytes(), source, output, sdk)).hexdigest() == expected, ('generated output differs', name)
    result = dict(passed=True, requiredOutputs=len(plan['targets']), commands=executed, generatedHashes=generated,
        generatorSourceHashes=initial, pythonRuntime=dict(executableSha256=sha(python), version=version, files=dict(sorted(requirements.items()))),
        auxiliaryGeneratorsReplayed=recipe['version']==5,
        pythonPrefix=str(prefix), generatedSnapshotsReused=False, qapiAndTraceRegenerated=True, configurationGeneratorsReplayed=False,
        pythonReadAudit=True, syscallClosureProved=False)
    save(output/'generation-report.json', result)
    return result


def prepare(args):
    # Only preparation reads the original generator source tree. Replays use
    # the new packet and explicit Python/SDK prerequisites exclusively.
    from native_packet_sdk import packet, sdk_files
    parent_dir = args.packet.resolve()
    parent = packet(parent_dir)
    assert parent['version'] == 3
    sdk_files(parent, args.sdk_root.resolve())
    old_out = Path(parent['files']['fs/native/out-module/config-host.h']['origin']).parent
    old_src = old_out.parent/'src-module'
    text = (parent_dir/'fs/native/out-module/build.ninja').read_text(encoding='utf-8')
    extended = args.profile == 'arm-auxiliary'
    targets = {n: row['templateSha256'] for n, row in parent['files'].items()
        if n.startswith(('fs/native/out-module/qapi/', 'fs/native/out-module/trace/')) or (extended and auxiliary(n))}
    commands, events, transitive = [], set(), set()
    for line in text.splitlines():
        if not line.startswith(' COMMAND = '):
            continue
        parts = shlex.split(line.split(' = ', 1)[1])
        if any('qapi-gen.py' in value for value in parts) and parts[-1] == '../src-module/qapi/qapi-schema.json':
            commands.append(dict(kind='qapi', arguments=parts[1:]))
        elif any('tracetool.py' in value for value in parts) and 'fs/native/out-module/'+parts[-1] in targets:
            commands.append(dict(kind='trace', arguments=parts[1:]))
            value = parts[-2].replace('@@SOURCE@@/native/src-module', old_src.as_posix()).replace('@@SOURCE@@/native/out-module', old_out.as_posix())
            path = Path(value)
            path = path.resolve() if path.is_absolute() else (old_out/path).resolve()
            if path.is_relative_to(old_src):
                events.add(path)
            else:
                assert path.is_relative_to(old_out) and path.name.endswith('.trace-events')
                transitive.add(path.relative_to(old_out).as_posix())
    assert len(commands) == 259 and commands[0]['kind'] == 'qapi'
    kit = sorted(set([old_src/'scripts/qapi-gen.py', old_src/'scripts/tracetool.py',
        *(old_src/'scripts/qapi').rglob('*.py'), *(old_src/'scripts/tracetool').rglob('*.py'),
        *(old_src/'qapi').rglob('*.json'), *events]))
    if extended:
        extra_commands = auxiliary_commands(text, targets)
        commands += extra_commands
        additions = []
        for row in extra_commands:
            for value in row['arguments']:
                if value == row['output']:
                    continue
                expanded = value.replace('@@SOURCE@@/native/src-module', old_src.as_posix()).replace('@@SOURCE@@/native/out-module', old_out.as_posix())
                path = Path(expanded)
                path = path.resolve() if path.is_absolute() else (old_out/path).resolve()
                if path.is_file():
                    assert path.is_relative_to(old_src), ('auxiliary input outside source', path)
                    additions.append(path)
        kit = sorted(set([*kit, *additions]))
    extra = {}
    for path in kit:
        name = 'fs/native/src-module/'+path.relative_to(old_src).as_posix()
        if name in parent['files']:
            assert sha(path) == parent['files'][name]['templateSha256']
        else:
            extra[name] = dict(origin=str(path), originSha256=sha(path), templateSha256=sha(path))
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    recipe = copy.deepcopy(parent)
    recipe['version'] = 5 if extended else 4
    recipe['files'] = {n: row for n, row in parent['files'].items() if n not in targets}
    recipe['files'].update(extra)
    for name, row in recipe['files'].items():
        original = Path(row['origin']) if name in extra else parent_dir/name
        dest = child(out, name)
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(original, dest)
        assert sha(dest) == row['templateSha256']
    for name in (parent['archiveProfile']['parentRecipe'], parent['archiveProfile']['parentMap']):
        shutil.copy2(child(parent_dir, name), child(out, name))
    shutil.copy2(parent_dir/'recipe.json', out/'generation-parent-recipe.json')
    directory = Path(__file__).resolve().parent
    for original, name in ((directory/'native_packet_sdk.py', 'replay.py'), (Path(__file__).resolve(), 'native_generators.py'),
                           (directory/'native_generator_driver.py', 'native_generator_driver.py')):
        shutil.copy2(original, out/name)
    plan = dict(targets=targets, addedInputs=extra, commands=commands, generatedTraceInputs=sorted(transitive), relativePathStyle='posix')
    save(out/'generator-plan.json', plan)
    recipe['generation'] = dict(plan='generator-plan.json', planSha256=sha(out/'generator-plan.json'),
        parentRecipe='generation-parent-recipe.json', parentRecipeSha256=sha(out/'generation-parent-recipe.json'),
        moduleSha256=sha(out/'native_generators.py'), driverSha256=sha(out/'native_generator_driver.py'))
    recipe['replaySha256'] = sha(out/'replay.py')
    recipe['scope'] = 'Frozen 722-unit ARM profile with bound QAPI/trace and optional keymap/block/GDB generators; remaining snapshots, Python/SDK provisioning/sources/notices, distribution and full audit remain open.'
    save(out/'recipe.json', recipe)
    (out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n')
    # Observe the isolated runtime using a fresh source tree with no target
    # snapshots. Freeze the requirements before accepting a replay packet.
    validation = out.with_name(out.name+'-preparation-validation')
    validation.mkdir()
    source = validation/'source'
    source.mkdir()
    for name in recipe['files']:
        dest = child(source, name[3:])
        dest.parent.mkdir(parents=True, exist_ok=True)
        raw = child(out, name).read_bytes()
        for token, value in ((b'@@SOURCE@@', source.as_posix()), (b'@@OUTPUT@@', validation.as_posix()), (b'@@SDK@@', args.sdk_root.resolve().as_posix())):
            raw = raw.replace(token, value.encode())
        dest.write_bytes(raw)
    result = generate(out, recipe, source, args.sdk_root.resolve(), validation, Path(sys.executable), observe=True)
    recipe['generation']['pythonRuntime'] = result['pythonRuntime']
    save(out/'recipe.json', recipe)
    (out/'recipe.sha256').write_text(sha(out/'recipe.json')+'\n')
    packet(out)
    save(out/'generation-preparation.json', dict(passed=True, parentPacket=str(parent_dir), recipeSha256=sha(out/'recipe.json'),
        outputsRegenerated=len(targets), addedGeneratorInputs=len(extra), generatedTraceInputs=len(transitive),
        ownInputs={str(directory/name): sha(directory/name) for name in ('native_generators.py', 'native_generator_driver.py', 'native_packet_sdk.py')},
        sourceBodiesPublished=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, output=str(out), outputsRegenerated=len(targets), addedGeneratorInputs=len(extra))), flush=True)


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('packet', 'sdk-root', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--profile', choices=('qapi-trace', 'arm-auxiliary'), default='qapi-trace')
    prepare(parser.parse_args())
