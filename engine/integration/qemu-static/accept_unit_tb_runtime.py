"""Run the unit-TB rebuild gates sequentially, then validate a local Main bundle.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import subprocess
import sys
import uuid
from test_service_api import ROOT, sha, save


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('native', 'parent-native', 'packet', 'update', 'executed-loader', 'main-reference', 'main-cache',
             'irq-fixture', 'functional-reference', 'wire-reference', 'editor-reference', 'compilation', 'output')
    for name in names:
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--main-current',type=Path,help='Reuse an already rebuilt Main after verifying its complete receipt')
    args = parser.parse_args()
    native = json.loads(args.native.read_text())
    assert native['passed'] and native['sourceUnits'] == 722 and not native['nativeObjectReuse']
    profile_version=json.loads(args.update.read_text())['version']
    assert profile_version in (8,9)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    tools = Path(__file__).resolve().parent
    source_names = ('verify_native_owned_build.py', 'build_avr_clock_editor.py', 'build_current_irq_benchmark.py',
        'test_unit_tb_hint.py', 'test_unit_tb_guards.py',
        'test_sam3x_session.py', 'test_io_admission_performance.py', 'prepare_development_arm_runtime.py',
        'test_development_arm_editor.py', 'prepare_development_f411_bundle.py')
    inputs = {str(tools / name): sha(tools / name) for name in source_names}
    inputs[str(Path(__file__).resolve())] = sha(__file__)
    for name in names:
        path = getattr(args, name.replace('-', '_')).resolve()
        if path.is_file():
            inputs[str(path)] = sha(path)
    if args.main_current:inputs[str(args.main_current.resolve())]=sha(args.main_current)
    paths, commands = {}, []

    def run(name, source, flags):
        directory = out / name
        command = [sys.executable, '-B', str(tools / source), *map(str, flags), '--output', str(directory)]
        log = out / (name + '.log')
        started = datetime.now(timezone.utc).isoformat()
        print('starting ' + name, flush=True)
        with log.open('wb') as stream:
            process = subprocess.Popen(command, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT)
            row = dict(name=name, command=command, cwd=str(ROOT), pid=process.pid, startedUtc=started, log=str(log))
            commands.append(row)
            save(out / 'commands.json', commands)
            try:
                code = process.wait(timeout=900)
            except subprocess.TimeoutExpired:
                # Do not restart or overlap a process whose observation expired.
                row['observationTimedOut'] = True
                save(out / 'commands.json', commands)
                raise
        row.update(returncode=code, completedUtc=datetime.now(timezone.utc).isoformat(), logSha256=sha(log))
        save(out / 'commands.json', commands)
        assert not code, (name, log.read_text(errors='replace')[-2500:])
        report = directory / 'report.json'
        result = json.loads(report.read_text())
        assert result['passed'], name
        paths[name] = str(report)
        print('passed ' + name, flush=True)
        return result

    run('verification', 'verify_native_owned_build.py', ['--native', args.native, '--parent-native', args.parent_native,
        '--packet', args.packet, '--update', args.update, '--executed-loader', args.executed_loader])
    if args.main_current:
        main=json.loads(args.main_current.read_text());assert main['passed'] and main['productionMain']
        for group in ('inputs','protected','artifacts'):
            for file,digest in main[group].items():assert sha(file)==digest,file
        paths['main']=str(args.main_current.resolve())
        print('verified existing main',flush=True)
    else:
        run('main', 'build_avr_clock_editor.py', ['--reference', args.main_reference, '--cache-root', args.main_cache])
    run('irq-core', 'build_current_irq_benchmark.py', ['--core', paths['main']])
    run('functional', 'test_unit_tb_hint.py', ['--candidate', args.native, '--parent-native', args.parent_native,
        '--reference', args.functional_reference])
    run('guards', 'test_unit_tb_guards.py', ['--native', args.native, '--functional', paths['functional']])
    run('sam3x', 'test_sam3x_session.py', ['--provider-manifest', args.native, '--jobs', '1'])
    # All compilers/diagnostic builds finish before these unprofiled windows.
    run('performance', 'test_io_admission_performance.py', ['--native', args.native, '--reference', args.parent_native,
        '--benchmark', args.irq_fixture, '--current-core', paths['irq-core']])
    tag = native['providerSha256'][:12] + '-' + uuid.uuid4().hex[:8]
    runtime_directory = ROOT / 'build/lqemu-dev' / (('arm-view-v9-' if profile_version==9 else 'arm-unit-v8-') + tag)
    runtime = run('runtime', 'prepare_development_arm_runtime.py', ['--native', args.native,
        '--verification', paths['verification'], '--functional', paths['functional'],
        '--reference-functional', args.wire_reference, '--destination', runtime_directory])
    run('editor', 'test_development_arm_editor.py', ['--core', paths['main'], '--runtime', paths['runtime'],
        '--reference', args.editor_reference, '--compilation', args.compilation])
    bundle_directory = ROOT / 'build/lqemu-dev' / ('f411-main-v'+str(profile_version)+'-' + tag)
    bundle = run('bundle', 'prepare_development_f411_bundle.py', ['--core', paths['main'], '--runtime', paths['runtime'],
        '--editor', paths['editor'], '--destination', bundle_directory])
    final = run('relocated-editor', 'test_development_arm_editor.py', ['--core', paths['bundle'], '--runtime', paths['bundle'],
        '--reference', args.editor_reference, '--compilation', args.compilation])
    assert final['epochs'] == 28 and final['baselineHistoriesEqual'] and final['providerSha256'] == native['providerSha256']
    for file, digest in inputs.items():
        assert sha(file) == digest, file
    artifacts = {str(out / 'commands.json'): sha(out / 'commands.json')}
    artifacts.update({str(log): sha(log) for log in out.glob('*.log')})
    artifacts.update({file: sha(file) for file in paths.values()})
    save(out / 'report.json', dict(passed=True, inputs=inputs, artifacts=artifacts, commands=commands, stages=paths,
        nativeReportSha256=sha(args.native), providerSha256=native['providerSha256'], core=bundle['core'],
        provider=bundle['provider'], runtimeManifest=bundle['runtimeManifest'], finalLayoutEpochs=28,
        compilerJobs=1, sourceUnits=722, nativeObjectReuse=False, globalSettingsChanged=False,
        mainReceiptReused=bool(args.main_current),ownedProfileVersion=profile_version,
        fullSam3xAcceptance=False, fullAuditComplete=False))
    print(json.dumps(dict(passed=True, stages=len(paths), finalLayoutEpochs=28, provider=bundle['provider'])))


if __name__ == '__main__':
    main()
