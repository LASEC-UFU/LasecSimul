"""Test relocated generation, output oracles and Python file-access controls.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from native_packet_sdk import packet, sdk_files, sha, save


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('packet', 'sdk-root', 'output'):
        parser.add_argument('--'+name, type=Path, required=True)
    a = parser.parse_args()
    original, sdk, out = a.packet.resolve(), a.sdk_root.resolve(), a.output.resolve()
    original_files = {f.relative_to(original).as_posix():sha(f) for f in original.rglob('*') if f.is_file()}
    recipe = packet(original)
    assert recipe['version'] in (4,5,6)
    target_count, command_count = (632,287) if recipe['version']==6 else (624,279) if recipe['version']>=5 else (604,259)
    prerequisites = sdk_files(recipe, sdk)
    out.mkdir(parents=True, exist_ok=False)
    inputs = {str(Path(__file__).resolve()):sha(__file__), str(original/'recipe.json'):sha(original/'recipe.json')}
    for name in ('native_packet_sdk.py', 'native_generators.py', 'native_generator_driver.py'):
        path = Path(__file__).with_name(name).resolve()
        inputs[str(path)] = sha(path)
    commands, cases = [], []

    def clone(name):
        dest = out/name
        dest.mkdir()
        names = [*recipe['files'], 'recipe.json', 'recipe.sha256', 'replay.py', 'native_generators.py', 'native_generator_driver.py',
            recipe['generation']['plan'], recipe['generation']['parentRecipe'],
            recipe['archiveProfile']['parentRecipe'], recipe['archiveProfile']['parentMap']]
        if recipe['version']==6:
            names += ['decoder-order-evidence.zip','decoder-reference-recipe.json','decoder-reference-plan.json','native_decoder_order.py']
        for name in names:
            file = dest/name
            file.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(original/name, file)
        return dest

    def rewrite(path, changed):
        save(path/'recipe.json', changed)
        (path/'recipe.sha256').write_text(sha(path/'recipe.json')+'\n')

    def run(name, command, expected=0, marker=None, absent=None):
        log = out/(name+'.log')
        with log.open('wb') as stream:
            result = subprocess.run(list(map(str, command)), stdout=stream, stderr=subprocess.STDOUT, timeout=180)
        commands.append(dict(name=name, command=list(map(str, command)), returncode=result.returncode, expected=expected,
            log=log.name, logSha256=sha(log)))
        save(out/'commands.json', commands)
        assert (result.returncode == 0 if expected == 0 else result.returncode != 0), name
        if marker:
            assert marker in log.read_bytes(), name
        if absent:
            assert not absent.exists(), name
        cases.append(dict(name=name, passed=True, outputAbsent=bool(absent)))
        save(out/'cases.json', cases)

    def replay(path, target, mode='generate'):
        return [sys.executable, path/'replay.py', mode, '--packet', path, '--sdk-root', sdk, '--output', target, '--jobs', '2']

    relocated = clone('relocated packet with spaces')
    generated = out/'fresh generated source with spaces'
    run('relocated-generation', replay(relocated, generated), marker=('"generatedOutputs": '+str(target_count)).encode())
    positive = json.loads((generated/'generation-report.json').read_text())
    assert positive['passed'] and not positive['generatedSnapshotsReused'] and positive['requiredOutputs'] == target_count
    assert len(positive['commands']) == command_count
    cached = clone('ignored-bytecode-cache')
    cache = cached/'__pycache__'/('native_generators.cpython-%d%d.pyc' % sys.version_info[:2])
    cache.parent.mkdir()
    cache.write_bytes(b'deliberately invalid bytecode cache\n')
    cache_hash = sha(cache)
    if recipe['version']==6:
        order_cache = cache.with_name(cache.name.replace('native_generators','native_decoder_order'))
        order_cache.write_bytes(b'deliberately invalid decoder bytecode cache\n')
        order_cache_hash = sha(order_cache)
    run('ignored-bytecode-cache', [sys.executable, cached/'replay.py', 'verify', '--packet', cached, '--sdk-root', sdk],
        marker=b'packet and SDK verified')
    assert sha(cache) == cache_hash
    if recipe['version']==6:
        assert sha(order_cache)==order_cache_hash
    for name in ('optimized-python', 'jobs-0', 'jobs-3'):
        target = out/(name+'-absent')
        command = replay(relocated, target, mode='build')
        if name == 'optimized-python':
            command.insert(1, '-O')
            marker = b'verification requires Python without -O'
        else:
            command[-1] = name[-1]
            marker = b'jobs must be between 1 and 2'
        run(name, command, expected=1, marker=marker, absent=target)
    altered = clone('altered-generator-input')
    file = altered/'fs/native/src-module/scripts/qapi-gen.py'
    file.write_bytes(file.read_bytes()+b'\n# deliberate input fingerprint control\n')
    run('altered-generator-input', replay(altered, out/'altered-input-absent'), expected=1, marker=b'qapi-gen.py', absent=out/'altered-input-absent')
    altered = clone('altered-plan')
    file = altered/recipe['generation']['plan']
    file.write_bytes(file.read_bytes()+b'\n')
    run('altered-plan', replay(altered, out/'altered-plan-absent'), expected=1,
        marker=b'generator plan fingerprint changed', absent=out/'altered-plan-absent')
    seeded = clone('seeded-generated-snapshot')
    changed = copy.deepcopy(recipe)
    parent = json.loads((original/recipe['generation']['parentRecipe']).read_text())
    target = next(n for n in parent['files'] if n.startswith('fs/native/out-module/qapi/'))
    changed['files'][target] = parent['files'][target]
    old_parent = Path(json.loads((original/'generation-preparation.json').read_text())['parentPacket'])
    file = seeded/target
    file.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(old_parent/target, file)
    rewrite(seeded, changed)
    run('seeded-generated-snapshot', replay(seeded, out/'seeded-absent'), expected=1, marker=b'AssertionError', absent=out/'seeded-absent')
    # A deliberately wrong OWN driver is allowed through its updated digest;
    # generated bytes must still fail the independent frozen-output oracle.
    wrong = clone('wrong-output-driver')
    file = wrong/'native_generator_driver.py'
    lines = file.read_text(encoding='utf-8').splitlines(True)
    found = [i for i, line in enumerate(lines) if 'os.path.relpath = lambda' in line]
    assert len(found) == 1
    lines[found[0]] = '    os.path.relpath = original_relpath\n'
    file.write_bytes(''.join(lines).encode())
    changed = copy.deepcopy(recipe)
    changed['generation']['driverSha256'] = sha(file)
    rewrite(wrong, changed)
    failed = out/'wrong-output-build'
    run('wrong-generated-output', replay(wrong, failed, mode='build'), expected=1, marker=b'generated output differs')
    assert not (failed/'prebuild.json').exists() and not list(failed.glob('*.obj'))
    if recipe['version']>=5:
        wrong_aux = clone('wrong-auxiliary-driver')
        file = wrong_aux/'native_generator_driver.py'
        text = file.read_text(encoding='utf-8')
        anchor = '    modules = {}\n'
        assert text.count(anchor) == 1
        replacement = ('    if script.name == "keymap-gen":\n'
            '        for path in output_files:\n'
            '            with open(path, "ab") as stream:stream.write(b"\\n/* deliberate bad keymap output */\\n")\n'+anchor)
        file.write_bytes(text.replace(anchor,replacement).encode())
        changed = copy.deepcopy(recipe)
        changed['generation']['driverSha256'] = sha(file)
        rewrite(wrong_aux, changed)
        failed_aux = out/'wrong-auxiliary-build'
        run('wrong-auxiliary-output', replay(wrong_aux, failed_aux, mode='build'), expected=1, marker=b'generated output differs')
        assert not (failed_aux/'prebuild.json').exists() and not list(failed_aux.rglob('*.obj'))
    if recipe['version']==6:
        for label,filename,marker in (
            ('altered-decoder-policy','native_decoder_order.py',b'decoder policy fingerprint changed'),
            ('altered-decoder-evidence','decoder-order-evidence.zip',b'decoder evidence fingerprint changed')):
            altered = clone(label)
            file = altered/filename
            file.write_bytes(file.read_bytes()+b'\n')
            target = out/(label+'-absent')
            run(label,replay(altered,target,mode='build'),expected=1,marker=marker,absent=target)
        decoder_seed = clone('seeded-decoder-snapshot')
        changed = copy.deepcopy(recipe)
        target = next(n for n in parent['files'] if '/decode-' in n and n.endswith('.inc'))
        changed['files'][target] = parent['files'][target]
        file = decoder_seed/target
        file.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(old_parent/target,file)
        rewrite(decoder_seed,changed)
        run('seeded-decoder-snapshot',replay(decoder_seed,out/'seeded-decoder-absent'),expected=1,
            marker=b'AssertionError',absent=out/'seeded-decoder-absent')
        wrong_decoder = clone('wrong-decoder-order')
        file = wrong_decoder/'native_generator_driver.py'
        text = file.read_text()
        anchor = "return order_function(self.graph,globals_['CycleError'],decoder_graphs)"
        assert text.count(anchor)==1
        text = text.replace(anchor,"return list(reversed(order_function(self.graph,globals_['CycleError'],decoder_graphs)))")
        file.write_bytes(text.encode())
        changed = copy.deepcopy(recipe)
        changed['generation']['driverSha256'] = sha(file)
        rewrite(wrong_decoder,changed)
        failed = out/'wrong-decoder-build'
        run('wrong-decoder-order',replay(wrong_decoder,failed,mode='build'),expected=1,marker=b'generated output differs')
        assert not (failed/'prebuild.json').exists() and not list(failed.rglob('*.obj'))
    probes = out/'audit-probes'
    probes.mkdir()
    source = probes/'source'
    scripts = source/'native/src-module/scripts'
    scripts.mkdir(parents=True)
    cwd = source/'native/out-module'
    cwd.mkdir(parents=True)
    outside = probes/'outside-marker.txt'
    outside.write_text('not-read-or-written\n')
    protected = scripts/'input-marker.txt'
    protected.write_text('not-modified\n')
    before = {str(f):sha(f) for f in (outside, protected)}
    snippets = {
        'read-escape': ('open('+repr(str(outside))+').read()', 'GENERATOR_READ_ESCAPE'),
        'write-escape': ('open('+repr(str(protected))+', "w").write("bad")', 'GENERATOR_WRITE_ESCAPE'),
        'spawn': ('import subprocess; subprocess.run([sys.executable, "-c", "pass"])', 'GENERATOR_PROCESS_OR_NETWORK_DENIED'),
    }
    if recipe['version']>=5:
        neighbor = source/'native/out-module/qapi/neighbor.h'
        neighbor.parent.mkdir()
        snippets['write-undeclared-output'] = ('open('+repr(str(neighbor))+', "w").write("bad")', 'GENERATOR_WRITE_ESCAPE')
    for name, (body, marker) in snippets.items():
        script = scripts/(name+'.py')
        script.write_text('import sys\n'+body+'\n', encoding='utf-8', newline='\n')
        report = probes/(name+'.json')
        command = [sys.executable, '-I', '-S', '-B', str(relocated/'native_generator_driver.py'), '--source', str(source),
            '--report', str(report), '--script', str(script)]
        if name=='write-undeclared-output':
            command += ['--output-file',str(source/'native/out-module/ui/only.c.inc')]
        run('audit-'+name, command, expected=1, marker=marker.encode())
        data = json.loads(report.read_text())
        assert data['denied'] and not data['passed']
    for name, digest in {**inputs, **prerequisites, **before}.items():
        assert sha(name) == digest, name
    assert sha(original/'recipe.json') == inputs[str(original/'recipe.json')]
    assert original_files == {f.relative_to(original).as_posix():sha(f) for f in original.rglob('*') if f.is_file()}
    save(out/'report.json', dict(passed=True, inputs=inputs, prerequisites=prerequisites, cases=cases, commands=commands,
        relocatedPacket=str(relocated), generatedReport=str(generated/'generation-report.json'),
        generatedReportSha256=sha(generated/'generation-report.json'), requiredOutputs=target_count, generatorCommands=command_count,
        decoderOrderOutputOracleRejected=recipe['version']==6,decoderPolicyAndEvidenceBound=recipe['version']==6,
        wrongOutputRejectedBeforeCompiler=True, auxiliaryOutputOracleRejected=recipe['version']>=5,
        exactOutputWritePolicyChecked=recipe['version']>=5, pythonAuditProbes=4 if recipe['version']>=5 else 3,
        nativeObjectReuse=False, nativeBuildPerformed=False,
        packetUnchangedIncludingFileSet=True, boundModuleBytecodeCacheIgnored=True, syscallClosureProved=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, cases=len(cases), requiredOutputs=target_count)), flush=True)


if __name__ == '__main__':
    main()
